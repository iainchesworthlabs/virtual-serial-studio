//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "mcp_command.hpp"
#include "mcp_server.hpp"
#include "token_file_argument.hpp"

#include <boost/json.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <iostream>
#include <istream>
#include <limits>
#include <mutex>
#include <optional>
#include <ostream>
#include <string_view>
#include <thread>
#include <utility>

namespace vss_cli
{

namespace
{

namespace json = boost::json;

constexpr int exit_ok = 0;
constexpr int exit_usage = 2;

/// What a message is for the queue: the id of a request, as JSON, and the id
/// of the request that a notification gives up.
struct message_kind
{
    std::string id;
    std::string cancels;
};

message_kind kind_of(std::string_view message)
{
    message_kind kind;
    boost::system::error_code failed;
    const json::value parsed = json::parse(message, failed);
    const json::object* object = failed ? nullptr : parsed.if_object();
    if (object == nullptr)
        return kind;
    if (const json::value* id = object->if_contains("id"))
        kind.id = json::serialize(*id);
    const json::value* method = object->if_contains("method");
    const json::value* params = object->if_contains("params");
    if (method != nullptr && *method == "notifications/cancelled" &&
        params != nullptr && params->is_object())
    {
        if (const json::value* id =
                params->get_object().if_contains("requestId"))
            kind.cancels = json::serialize(*id);
    }
    return kind;
}

/// The messages that wait for an answer, and the one that has its turn.
class message_queue
{
public:
    struct entry
    {
        std::string text;
        std::string id;
    };

    /// Called by the thread that reads.
    void add(std::string text)
    {
        message_kind kind = kind_of(text);
        const std::scoped_lock lock(mutex_);
        if (!kind.cancels.empty())
        {
            std::erase_if(waiting_, [&](const entry& each)
                          { return each.id == kind.cancels; });
            if (current_ == kind.cancels)
            {
                given_up_ = true;
                stopped_.store(true);
            }
            return;
        }
        waiting_.push_back({std::move(text), std::move(kind.id)});
        changed_.notify_one();
    }

    void end()
    {
        const std::scoped_lock lock(mutex_);
        ended_ = true;
        stopped_.store(true);
        changed_.notify_one();
    }

    /// The next message, or nothing when there is none and no more come.
    std::optional<std::string> next()
    {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return ended_ || !waiting_.empty(); });
        if (waiting_.empty())
            return std::nullopt;
        entry taken = std::move(waiting_.front());
        waiting_.pop_front();
        current_ = std::move(taken.id);
        given_up_ = false;
        stopped_.store(ended_);
        return std::move(taken.text);
    }

    /// Ends the turn of the message; false when its answer is not wanted.
    bool wanted()
    {
        const std::scoped_lock lock(mutex_);
        current_.clear();
        return !given_up_;
    }

    const std::atomic<bool>& stopped() const noexcept { return stopped_; }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<entry> waiting_;
    std::string current_;
    std::atomic<bool> stopped_{false};
    bool given_up_ = false;
    bool ended_ = false;
};

struct command_line
{
    std::string instance;
    std::optional<std::string> token_file;
    std::optional<std::uint16_t> loopback_port;
    bool allow_changes = false;
};

/// The value of `word` when it is `<name>=<value>` with a value.
std::optional<std::string_view> value_of(std::string_view word,
                                         std::string_view name)
{
    if (!word.starts_with(name) || word.size() <= name.size() + 1 ||
        word[name.size()] != '=')
        return std::nullopt;
    return word.substr(name.size() + 1);
}

std::optional<std::uint16_t> port_from(std::string_view text)
{
    std::uint16_t port = 0;
    for (const char digit : text)
    {
        if (digit < '0' || digit > '9')
            return std::nullopt;
        const int next = int{port} * 10 + (digit - '0');
        if (next > std::numeric_limits<std::uint16_t>::max())
            return std::nullopt;
        port = static_cast<std::uint16_t>(next);
    }
    return port == 0 ? std::nullopt : std::optional(port);
}

/// Says on stderr what is wrong with `arguments` when it gives nothing.
std::optional<command_line>
read_command_line(const std::vector<std::string>& arguments)
{
    command_line line;
    for (std::size_t index = 1; index < arguments.size(); ++index)
    {
        const std::string& word = arguments[index];
        if (const auto instance = value_of(word, "--instance"))
        {
            line.instance = *instance;
        }
        else if (const auto file = value_of(word, "--token-file"))
        {
            line.token_file = *file;
        }
        else if (const auto port = value_of(word, "--loopback-port"))
        {
            line.loopback_port = port_from(*port);
            if (!line.loopback_port)
            {
                std::fputs("mcp: --loopback-port= takes 1 to 65535\n", stderr);
                return std::nullopt;
            }
        }
        else if (word == "--allow-changes")
        {
            line.allow_changes = true;
        }
        else
        {
            std::fprintf(stderr, "mcp: cannot use %s\n", word.c_str());
            return std::nullopt;
        }
    }
    if (line.loopback_port && !line.token_file)
    {
        std::fputs("mcp: --loopback-port= needs --token-file=\n", stderr);
        return std::nullopt;
    }
    return line;
}

} // namespace

const char* mcp_usage() noexcept
{
    return "  vss_cli mcp [--allow-changes] [--instance=<name>]\n"
           "           [--token-file=<file> [--loopback-port=<port>]]\n"
           "      Let an assistant that speaks the Model Context Protocol "
           "(MCP)\n"
           "      read your ports through vss_gate.  The assistant starts "
           "this\n"
           "      command itself; it talks on standard input and output.  The\n"
           "      tools list the ports and links and watch the bytes of a "
           "port.\n"
           "      With --allow-changes there are also tools that send bytes, "
           "and\n"
           "      make, link and remove ports.  The gateway must allow it as\n"
           "      well: its --local-role, or the scopes of the token.\n"
           "\n";
}

void serve_mcp(const mcp_server& server, std::istream& in, std::ostream& out)
{
    message_queue queue;
    std::thread reader(
        [&]
        {
            std::string line;
            while (std::getline(in, line))
            {
                if (line.find_first_not_of(" \t\r") != std::string::npos)
                    queue.add(std::move(line));
                line.clear();
            }
            queue.end();
        });
    while (const auto message = queue.next())
    {
        const std::string answer = server.answer(*message, queue.stopped());
        if (queue.wanted() && !answer.empty())
            out << answer << '\n' << std::flush;
    }
    reader.join();
}

int command_mcp(const std::vector<std::string>& arguments,
                const std::string& version)
{
    const auto line = read_command_line(arguments);
    if (!line)
        return exit_usage;

    mcp_server::options options;
    options.version = version;
    options.allow_changes = line->allow_changes;
    options.gateway.name = "vss_cli mcp";
    options.gateway.instance = line->instance;
    options.gateway.loopback_port = line->loopback_port;
    if (line->token_file)
    {
        auto token = token_from_file(*line->token_file, "mcp");
        if (!token)
            return exit_usage;
        options.gateway.token = std::move(*token);
    }
    serve_mcp(mcp_server(std::move(options)), std::cin, std::cout);
    return exit_ok;
}

} // namespace vss_cli
