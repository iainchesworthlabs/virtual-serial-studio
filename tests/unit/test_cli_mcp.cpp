//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// `vss_cli mcp`: the messages of the Model Context Protocol in both of its
// forms, and the tools against a gateway and an agent of the test's own.
//

#include <vss/agent/server.hpp>
#include <vss/control/gateway.hpp>
#include <vss/studio/studio.hpp>

#include "mcp_command.hpp"
#include "mcp_server.hpp"
#include "scratch_directory.hpp"
#include "test_framework.hpp"

#include <boost/json.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace
{

namespace json = boost::json;
namespace control = vss::control;

std::string unique_name()
{
    static const unsigned random = std::random_device{}();
    static std::atomic<unsigned> counter{0};
    std::ostringstream out;
    out << "m" << std::hex << random << '-' << std::dec << counter.fetch_add(1);
    return out.str();
}

vss::agent::server_options agent_options(const std::string& instance)
{
    vss::agent::server_options options;
    options.instance = instance;
    return options;
}

/// A server for the instance `instance`, which need not run.
vss_cli::mcp_server server_for(const std::string& instance, bool allow_changes)
{
    vss_cli::mcp_server::options options;
    options.gateway.instance = instance;
    options.allow_changes = allow_changes;
    options.version = "1.2.3";
    return vss_cli::mcp_server(std::move(options));
}

json::object ask(const vss_cli::mcp_server& server, std::string_view message)
{
    const std::atomic<bool> stopped{false};
    const std::string answer = server.answer(message, stopped);
    REQUIRE(answer.find('\n') == std::string::npos);
    return json::parse(answer).as_object();
}

/// A request of revision 2026-07-28.
std::string modern(std::string_view method, json::object params = {})
{
    params["_meta"] = json::object{
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    return json::serialize(json::object{{"jsonrpc", "2.0"},
                                        {"id", 7},
                                        {"method", method},
                                        {"params", std::move(params)}});
}

std::string call(std::string_view tool, json::object arguments)
{
    return modern("tools/call",
                  {{"name", tool}, {"arguments", std::move(arguments)}});
}

/// A gateway and an agent, and calls of tools on them.
class world
{
public:
    explicit world(control::scope_set local, bool allow_changes = true)
        : agent_(app_, agent_options(instance_)),
          server_(server_for(instance_, allow_changes))
    {
        const auto agent_started = agent_.start();
        REQUIRE(agent_started);
        control::gateway_options options;
        options.instance = instance_;
        options.agent_instance = instance_;
        options.audit_directory = scratch_.path() / "audit";
        options.local_scopes = local;
        gate_ = std::make_unique<control::gateway>(std::move(options));
        const auto gate_started = gate_->start();
        REQUIRE(gate_started);
    }

    json::object result(std::string_view tool, json::object arguments) const
    {
        return ask(server_, call(tool, std::move(arguments)))
            .at("result")
            .as_object();
    }

    json::object good(std::string_view tool, json::object arguments) const
    {
        json::object found = result(tool, std::move(arguments));
        if (found.at("isError").as_bool())
            throw vss_test::failure(json::serialize(found));
        return found.at("structuredContent").as_object();
    }

    /// Why the tool refused.
    std::string refused(std::string_view tool, json::object arguments) const
    {
        const json::object found = result(tool, std::move(arguments));
        REQUIRE(found.at("isError").as_bool());
        return std::string(
            found.at("content").as_array().at(0).at("text").as_string());
    }

    std::string make_port(std::string_view name) const
    {
        return std::string(
            good("create_port", {{"name", name}}).at("port").as_string());
    }

    const vss_cli::mcp_server& server() const noexcept { return server_; }

private:
    std::string instance_ = unique_name();
    vss_test_support::scratch_directory scratch_;
    vss::studio app_;
    vss::agent::server agent_;
    std::unique_ptr<control::gateway> gate_;
    vss_cli::mcp_server server_;
};

bool has(std::string_view text, std::string_view part)
{
    return text.find(part) != std::string_view::npos;
}

} // namespace

TEST_CASE("cli mcp: discovery says the versions and what the server can do")
{
    const auto server = server_for("nobody", false);
    const json::object answer = ask(server, modern("server/discover"));
    REQUIRE_EQ(answer.at("id").as_int64(), 7);
    const json::object& result = answer.at("result").as_object();
    REQUIRE(result.at("resultType") == "complete");
    REQUIRE(result.at("supportedVersions").at(0) == "2026-07-28");
    REQUIRE(result.at("capabilities").as_object().contains("tools"));
    REQUIRE(result.contains("ttlMs"));
    REQUIRE(result.contains("cacheScope"));
    REQUIRE(result.at("_meta")
                .at("io.modelcontextprotocol/serverInfo")
                .at("version") == "1.2.3");
}

TEST_CASE("cli mcp: a client that begins with initialize is served")
{
    const auto server = server_for("nobody", false);
    const json::object known =
        ask(server, R"({"jsonrpc":"2.0","id":"a","method":"initialize",)"
                    R"("params":{"protocolVersion":"2025-06-18"}})");
    REQUIRE(known.at("id") == "a");
    REQUIRE(known.at("result").at("protocolVersion") == "2025-06-18");
    REQUIRE(!known.at("result").as_object().contains("resultType"));

    const json::object unknown =
        ask(server, R"({"jsonrpc":"2.0","id":1,"method":"initialize",)"
                    R"("params":{"protocolVersion":"1999-01-01"}})");
    REQUIRE(unknown.at("result").at("protocolVersion") == "2025-11-25");

    const json::object ping =
        ask(server, R"({"jsonrpc":"2.0","id":2,"method":"ping"})");
    REQUIRE(ping.at("result").as_object().empty());
}

TEST_CASE("cli mcp: what is not a good request has the right error")
{
    const auto server = server_for("nobody", false);
    const auto code = [&](std::string_view message)
    { return ask(server, message).at("error").at("code").as_int64(); };
    REQUIRE_EQ(code("{"), -32700);
    REQUIRE_EQ(code("[]"), -32600);
    REQUIRE_EQ(code(R"({"jsonrpc":"2.0","id":{},"method":"ping"})"), -32600);
    REQUIRE_EQ(code(modern("no/such")), -32601);
    REQUIRE_EQ(code(modern("ping")), -32601);
    REQUIRE_EQ(code(call("no_such_tool", {})), -32602);
    REQUIRE_EQ(code(R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":)"
                    R"({"_meta":{"io.modelcontextprotocol/protocolVersion":)"
                    R"("2026-07-28"}}})"),
               -32602);

    const json::object version =
        ask(server, R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":)"
                    R"({"_meta":{"io.modelcontextprotocol/protocolVersion":)"
                    R"("2031-01-01"}}})");
    REQUIRE_EQ(version.at("error").at("code").as_int64(), -32022);
    REQUIRE(version.at("error").at("data").at("requested") == "2031-01-01");
    REQUIRE(version.at("error").at("data").at("supported").at(0) ==
            "2026-07-28");

    const std::atomic<bool> stopped{false};
    REQUIRE(server
                .answer(R"({"jsonrpc":"2.0",)"
                        R"("method":"notifications/initialized"})",
                        stopped)
                .empty());
}

TEST_CASE("cli mcp: only tools that change nothing unless changes are allowed")
{
    const json::object reading =
        ask(server_for("nobody", false), modern("tools/list"));
    const json::array& few = reading.at("result").at("tools").as_array();
    REQUIRE_EQ(few.size(), std::size_t{2});
    for (const json::value& tool : few)
        REQUIRE(tool.at("annotations").at("readOnlyHint").as_bool());

    const json::object all =
        ask(server_for("nobody", true), modern("tools/list"));
    REQUIRE_EQ(all.at("result").at("tools").as_array().size(), std::size_t{7});

    // A client that calls a tool that was not listed does not get it.
    const world lab(control::role_control(), false);
    const json::object sly =
        ask(lab.server(), call("create_port", {{"name", "a"}}));
    REQUIRE_EQ(sly.at("error").at("code").as_int64(), -32602);
    REQUIRE(lab.good("list_ports", {}).at("ports").as_array().empty());
}

TEST_CASE("cli mcp: without a gateway a tool says what to start")
{
    const auto server = server_for(unique_name(), false);
    const json::object answer = ask(server, call("list_ports", {}));
    REQUIRE(answer.at("result").at("isError").as_bool());
    REQUIRE(has(json::serialize(answer), "vss_gate"));
}

TEST_CASE("cli mcp: ports are made, linked, heard and removed")
{
    const world lab(control::role_control());
    const std::string a = lab.make_port("a");
    const std::string b = lab.make_port("b");
    const json::object link = lab.good(
        "connect_ports", {{"first", a}, {"second", b}, {"one_way", true}});

    const json::object sent = lab.good("send_bytes", {{"port", a},
                                                      {"text", "AT\r\n"},
                                                      {"listen_port", b},
                                                      {"until_hex", "0d0a"},
                                                      {"seconds", 20}});
    REQUIRE_EQ(sent.at("sent").to_number<int>(), 4);
    const json::object& heard = sent.at("heard").as_object();
    REQUIRE(heard.at("until_found").as_bool());
    const json::value& piece = heard.at("traffic").at(0);
    // A loopback port sends what the link gives it and receives it again; the
    // engine tells the two in either order.
    REQUIRE((piece.at("direction") == "tx" || piece.at("direction") == "rx"));
    REQUIRE(piece.at("text") == "AT..");
    REQUIRE(piece.at("hex") == "41540d0a");

    const json::object listed = lab.good("list_ports", {});
    REQUIRE_EQ(listed.at("ports").as_array().size(), std::size_t{2});
    REQUIRE(listed.at("links").at(0).at("id") == link.at("link"));

    lab.good("disconnect_link", {{"link", link.at("link")}});
    lab.good("remove_port", {{"port", a}});
    lab.good("remove_port", {{"port", b}});
    REQUIRE(lab.good("list_ports", {}).at("ports").as_array().empty());
}

TEST_CASE("cli mcp: watching ends at the byte limit and at the time")
{
    const world lab(control::role_control());
    const std::string a = lab.make_port("a");
    const json::object cut = lab.good("send_bytes", {{"port", a},
                                                     {"hex", "00 01 02 03"},
                                                     {"listen_port", a},
                                                     {"max_bytes", 3},
                                                     {"seconds", 20}});
    REQUIRE_EQ(cut.at("heard").at("bytes").to_number<int>(), 3);
    REQUIRE(cut.at("heard").at("stopped_at_max_bytes").as_bool());

    const json::object quiet = lab.good(
        "watch_port", {{"port", a}, {"seconds", 0.2}, {"until_text", "OK"}});
    REQUIRE_EQ(quiet.at("bytes").to_number<int>(), 0);
    REQUIRE(!quiet.at("until_found").as_bool());
}

TEST_CASE("cli mcp: a wrong argument is refused and named")
{
    const world lab(control::role_control());
    const std::string a = lab.make_port("a");
    REQUIRE(has(lab.refused("watch_port", {}), "port is missing"));
    REQUIRE(has(lab.refused("watch_port", {{"port", 3}}), "port must be"));
    REQUIRE(has(lab.refused("watch_port", {{"port", "p_999"}}), "list_ports"));
    REQUIRE(has(lab.refused("watch_port", {{"port", a}, {"seconds", 3600}}),
                "seconds"));
    REQUIRE(has(lab.refused("watch_port", {{"port", a}, {"secs", 1}}), "secs"));
    REQUIRE(has(lab.refused("send_bytes", {{"port", a}}), "text or hex"));
    REQUIRE(
        has(lab.refused("send_bytes", {{"port", a}, {"hex", "0g"}}), "hex"));
    REQUIRE(has(
        lab.refused("send_bytes", {{"port", a}, {"hex", "00"}, {"text", "a"}}),
        "not both"));
    // Without listen_port these would be passed over.
    REQUIRE(has(
        lab.refused("send_bytes", {{"port", a}, {"text", "a"}, {"seconds", 1}}),
        "seconds"));
}

TEST_CASE("cli mcp: the gateway refuses what the connection may not do")
{
    const world lab(control::role_monitor());
    REQUIRE(lab.good("list_ports", {}).at("ports").as_array().empty());
    REQUIRE(has(lab.refused("create_port", {{"name", "a"}}), "does not allow"));
}

TEST_CASE("cli mcp: messages are answered in order until the input ends")
{
    std::istringstream in("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}\n"
                          "\r\n"
                          "{\"jsonrpc\":\"2.0\",\"method\":\"other\"}\n"
                          "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}");
    std::ostringstream out;
    vss_cli::serve_mcp(server_for("nobody", false), in, out);
    REQUIRE_EQ(out.str(), std::string("{\"jsonrpc\":\"2.0\",\"id\":1,"
                                      "\"result\":{}}\n"
                                      "{\"jsonrpc\":\"2.0\",\"id\":2,"
                                      "\"result\":{}}\n"));
}

TEST_CASE("cli mcp: a watch ends when the client gives it up")
{
    const world lab(control::role_control());
    const std::string a = lab.make_port("a");
    std::istringstream in(
        call("watch_port", {{"port", a}, {"seconds", 30}}) +
        "\n{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\","
        "\"params\":{\"requestId\":7}}\n"
        "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"ping\"}\n");
    std::ostringstream out;
    const auto begun = std::chrono::steady_clock::now();
    vss_cli::serve_mcp(lab.server(), in, out);
    REQUIRE(std::chrono::steady_clock::now() - begun <
            std::chrono::seconds(20));
    REQUIRE_EQ(out.str(),
               std::string("{\"jsonrpc\":\"2.0\",\"id\":8,\"result\":{}}\n"));
}

TEST_CASE("cli mcp: a command line it does not know ends with 2")
{
    REQUIRE_EQ(vss_cli::command_mcp({"mcp", "--all"}, "1"), 2);
    REQUIRE_EQ(vss_cli::command_mcp({"mcp", "--loopback-port=0"}, "1"), 2);
    REQUIRE_EQ(vss_cli::command_mcp({"mcp", "--loopback-port=5800"}, "1"), 2);
    REQUIRE_EQ(vss_cli::command_mcp({"mcp", "--token-file=/no/such"}, "1"), 2);
}
