//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// vss_agent - owns one studio for the user who starts it and serves it to
// that user's programs over a local pipe or socket, so the ports live as long
// as the agent does and not as long as the window or the command that made
// them.  docs/agent.md has the design; this is its first slice.
//

#include "platform/stop_signals_platform.hpp"

#include <vss/agent/local_stream.hpp>
#include <vss/agent/proto/error.hpp>
#include <vss/agent/server.hpp>
#include <vss/studio/studio.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/signal_set.hpp>

#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace
{

/// Exit codes, so a script and the tests can tell the cases apart.
constexpr int exit_ok = 0;
constexpr int exit_failed = 1;
constexpr int exit_usage = 2;
constexpr int exit_already_running = 3;

constexpr int longest_idle = 86400;

void print_usage()
{
    std::printf(
        "Virtual Serial Studio agent\n"
        "\n"
        "  vss_agent [--instance=<name>] [--exit-when-idle=<seconds>]\n"
        "      Keep this user's virtual ports and links running, and serve\n"
        "      them to `vss_cli agent ...` over a pipe or socket that only\n"
        "      this user can open.  Nothing listens on the network.\n"
        "      It runs until Ctrl-C, SIGTERM or `vss_cli agent stop`, and\n"
        "      closes every port when it stops.  One agent runs per user;\n"
        "      --instance names a separate one (letters, digits, _ and -),\n"
        "      which the tests use.\n"
        "      --exit-when-idle stops it once it had no port and no program\n"
        "      connected for that long (1 to 86400).  Studio starts it so.\n"
        "\n"
        "  vss_agent --version\n"
        "\n"
        "Virtual Serial Studio is free software under the GNU General Public\n"
        "License, version 3 or later.  This program comes with ABSOLUTELY NO\n"
        "WARRANTY; see LICENSE for details.\n");
}

/// Waits until the agent is asked to stop, or until it had no port and no
/// client for `idle`.  No `idle` is for ever.
void wait_for_the_end(vss::agent::server& server, const vss::studio& app,
                      std::optional<std::chrono::seconds> idle)
{
    if (!idle)
    {
        server.wait_for_stop_request();
        return;
    }
    constexpr std::chrono::milliseconds look_every{250};
    auto busy_at = std::chrono::steady_clock::now();
    while (!server.wait_for_stop_request(look_every))
    {
        const auto now = std::chrono::steady_clock::now();
        if (server.counters().clients != 0 || !app.snapshot().ports.empty())
            busy_at = now;
        else if (now - busy_at >= *idle)
            return;
    }
}

/// Calls `request_stop` on the server for Ctrl-C, SIGTERM and the system's
/// own stop signals.  The handler runs on a thread of this object, never in
/// the signal's own context.
class stop_signals
{
public:
    explicit stop_signals(vss::agent::server& server)
        : signals_(io_, SIGINT, SIGTERM)
    {
        vss_agent::platform::add_stop_signals(signals_);
        signals_.async_wait(
            [&server](boost::system::error_code cancelled, int)
            {
                if (!cancelled)
                    server.request_stop();
            });
        thread_ = std::thread([this] { io_.run(); });
    }

    ~stop_signals()
    {
        io_.stop();
        if (thread_.joinable())
            thread_.join();
    }

    stop_signals(const stop_signals&) = delete;
    stop_signals& operator=(const stop_signals&) = delete;

private:
    boost::asio::io_context io_;
    boost::asio::signal_set signals_;
    std::thread thread_;
};

} // namespace

int main(int argc, char** argv)
try
{
    std::string instance;
    std::optional<std::chrono::seconds> idle;
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view argument = argv[index];
        constexpr std::string_view instance_option = "--instance=";
        constexpr std::string_view idle_option = "--exit-when-idle=";
        if (argument == "--help" || argument == "-h")
        {
            print_usage();
            return exit_ok;
        }
        if (argument == "--version")
        {
            std::printf("vss_agent %s\n", vss::agent::agent_version().c_str());
            return exit_ok;
        }
        if (argument.starts_with(instance_option))
        {
            instance = argument.substr(instance_option.size());
            continue;
        }
        if (argument.starts_with(idle_option))
        {
            const std::string_view text = argument.substr(idle_option.size());
            int seconds = 0;
            const auto parsed = std::from_chars(
                text.data(), text.data() + text.size(), seconds);
            if (parsed.ec != std::errc{} ||
                parsed.ptr != text.data() + text.size() || seconds < 1 ||
                seconds > longest_idle)
            {
                std::fputs("vss_agent: --exit-when-idle takes 1 to 86400 "
                           "seconds\n",
                           stderr);
                return exit_usage;
            }
            idle = std::chrono::seconds(seconds);
            continue;
        }
        std::fprintf(stderr, "vss_agent: unknown option %s\n", argv[index]);
        print_usage();
        return exit_usage;
    }
    if (!vss::agent::valid_instance_name(instance))
    {
        std::fputs("vss_agent: an instance name is up to 32 letters, digits, "
                   "_ and -\n",
                   stderr);
        return exit_usage;
    }

    // The studio is made first and destroyed last: the server stops before
    // the hub does, and the ports close when the studio goes.
    vss::studio app;
    vss::agent::server_options options;
    options.instance = instance;
    vss::agent::server server(app, options);

    const auto started = server.start();
    if (!started)
    {
        if (started.error() == vss::agent::protocol_errc::already_running)
        {
            std::fputs("vss_agent: an agent is already running for this "
                       "user\n",
                       stderr);
            return exit_already_running;
        }
        std::fprintf(stderr, "vss_agent: cannot start: %s\n",
                     started.error().message().c_str());
        return exit_failed;
    }

    {
        const stop_signals signals(server);
        std::printf("vss_agent %s listening on %s\n",
                    vss::agent::agent_version().c_str(),
                    server.address().c_str());
        std::fflush(stdout);
        wait_for_the_end(server, app, idle);
    }
    server.stop();
    std::puts("vss_agent stopped");
    return exit_ok;
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "vss_agent: %s\n", error.what());
    return 1;
}
catch (...)
{
    std::fputs("vss_agent: unknown exception\n", stderr);
    return 1;
}
