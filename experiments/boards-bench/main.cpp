//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// boards_bench <plugin folder> <work folder> <USB serial number> <step>...
//
// Runs the plugin as Studio does, in the sandbox, and does the steps in its
// first panel.  The plugin sees only the serial device with that USB serial
// number, or with that path (COM14), so it can't open another one.  What the board prints is never shown.
//
//   select:<list>               chooses the one device
//   set:<control>=<JSON>        changes a control
//   press:<action>[=<text>]     presses a button, with the answer to its question
//   row:<action>[=<text>]       the same, for a button that works on a row
//   wait:<start of the status>  waits for it, 15 minutes at most
//   log:<text>                  waits until the note "log" has this text
//   about:<text>                the same for the note "about", which has the MAC
//                               address
//   sleep:<milliseconds>
//   rows                        shows the first list
//
// A file "licence" in the work folder is offered to the plugin as the licence
// of this computer.

#include "backend/plugin_device_owner.hpp"

#include <vss/plugin/api_licence.hpp>
#include <vss/plugin/host/device_point.hpp>
#include <vss/plugin/host/file_point.hpp>
#include <vss/plugin/host/licence_point.hpp>
#include <vss/plugin/host/panel_point.hpp>
#include <vss/plugin/host/service.hpp>
#include <vss/plugin/host/sandbox.hpp>
#include <vss/ports/serial_enumeration.hpp>
#include <vss/studio/studio.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
namespace plug = vss::plugin;
namespace host = vss::plugin::host;
namespace fs = std::filesystem;
using steady = std::chrono::steady_clock;

namespace
{

void line(const std::string& text)
{
    static const auto began = steady::now();
    std::printf("[%7.2f s] %s\n",
                std::chrono::duration<double>(steady::now() - began).count(),
                text.c_str());
    std::fflush(stdout);
}

template <class F> bool wait_for(const F& done, steady::duration most)
{
    const auto until = steady::now() + most;
    while (!done())
    {
        if (steady::now() > until)
            return false;
        std::this_thread::sleep_for(20ms);
    }
    return true;
}

int run(const std::vector<std::string>& args)
{
    if (args.size() < 4)
    {
        line("boards_bench <plugin folder> <work folder> <USB serial> "
             "<step>...");
        return 2;
    }
    const fs::path folder = fs::absolute(args[0]);
    const fs::path work = fs::absolute(args[1]);
    const std::string serial = args[2];
    fs::create_directories(work / "data");

    const auto devices = [serial]
    {
        auto all = vss::enumerate_serial_devices();
        std::erase_if(all,
                      [&](const vss::serial_device_info& each)
                      {
                          // An adapter with no serial number goes by its path.
                          if (serial.starts_with("COM"))
                              return each.path != serial;
                          return vss::gui::device_for_plugin(each).serial !=
                                 serial;
                      });
        return all;
    };
    const auto found = devices();
    if (serial != "none" && found.size() != 1)
    {
        line("there are " + std::to_string(found.size()) +
             " devices with this USB serial number");
        return 1;
    }
    const std::string path =
        found.empty() ? std::string("none") : found.front().path;
    line("device " + path);

    boost::asio::io_context io(1);
    boost::asio::io_context slow(1);
    auto guard = boost::asio::make_work_guard(io);
    auto slow_guard = boost::asio::make_work_guard(slow);
    vss::studio studio;
    auto hub = host::device_hub::create(
        vss::gui::make_device_owner(studio, studio.engine(), devices));
    auto panels = host::panel_hub::create();

    host::service_options options;
    plug::plugin_root root;
    root.directory = folder.parent_path();
    root.scope = plug::plugin_scope::for_user;
    options.roots.push_back(root);
    options.computer.program_directory = work;
    options.computer.trust_file = work / "trust.json";
    options.plan.data_root = work / "data";
    options.plan.seed = 1;
    options.plan.capabilities = {
        std::string(plug::device_session_capability),
        std::string(plug::chosen_files_capability),
        std::string(plug::licence_file_capability)};
    std::optional<vss::byte_buffer> licence;
    if (std::ifstream file(work / "licence", std::ios::binary); file)
    {
        const std::string text{std::istreambuf_iterator<char>(file), {}};
        licence.emplace();
        for (const char each : text)
            licence->push_back(static_cast<vss::byte_buffer::value_type>(each));
    }
    line(licence ? "licence file offered" : "no licence file");
    options.extensions = [&](const host::extension_context& context)
    {
        std::vector<std::unique_ptr<host::extension_handler>> out;
        const auto chosen = std::make_shared<host::chosen_paths>();
        out.push_back(panels->make_point(context, chosen));
        out.push_back(
            host::make_file_point(context, chosen, slow.get_executor()));
        out.push_back(hub->make_point(context));
        out.push_back(
            host::make_licence_point(context, [&licence] { return licence; }));
        return out;
    };
    auto service = host::plugin_service::create(
        io.get_executor(), slow.get_executor(), std::move(options));
    service->rescan();
    std::thread io_thread([&] { io.run(); });
    std::thread slow_thread([&] { slow.run(); });

    const auto plugin_now = [&]() -> const host::service_plugin*
    {
        static std::shared_ptr<const host::service_snapshot> held;
        held = service->snapshot();
        for (const auto& each : held->plugins)
            if (each.directory.filename() == folder.filename())
                return &each;
        return nullptr;
    };
    std::string plugin_id;
    std::string panel_id;
    const auto view = [&] { return panels->last_view(plugin_id, panel_id); };

    const auto steps = [&]
    {
        if (!wait_for(
                [&]
                {
                    const auto* const now = plugin_now();
                    return now != nullptr && now->declared.has_value();
                },
                60s))
        {
            line("the plugin was not found or its manifest was refused");
            if (const auto* const now = plugin_now())
                line(now->detail);
            return false;
        }
        {
            const auto* const now = plugin_now();
            plugin_id = now->id;
            panel_id = now->declared->panels.at(0).id;
            plug::plugin_decision decision;
            decision.plugin_id = now->id;
            decision.hash = now->hash;
            decision.key_id = now->key_id;
            if (now->level)
                decision.level = *now->level;
            decision.enabled = true;
            for (const auto& each : now->asked)
                decision.granted.push_back(each.name);
            decision.run_without_sandbox =
                std::getenv("BOARDS_BENCH_NO_SANDBOX") != nullptr;
            decision.decided_on = std::chrono::floor<std::chrono::days>(
                std::chrono::system_clock::now());
            service->decide(decision);
        }
        const auto open = [&]
        { return panels->open(plugin_id, panel_id) && view() != nullptr; };
        if (!wait_for(open, 60s))
        {
            line("the plugin did not show its panel");
            if (const auto* const now = plugin_now())
                line(now->detail + " " + now->problem.message());
            return false;
        }
        line("the plugin runs");

        for (std::size_t at = 3; at < args.size(); ++at)
        {
            const std::string& step = args[at];
            line("> " + step);
            const auto colon = step.find(':');
            const std::string what = step.substr(0, colon);
            const std::string rest =
                colon == std::string::npos ? "" : step.substr(colon + 1);
            const auto equals = rest.find('=');
            const std::string name = rest.substr(0, equals);
            const std::string value =
                equals == std::string::npos ? "" : rest.substr(equals + 1);
            plug::panel_event_message event;
            event.panel = panel_id;
            event.item = name;
            if (what == "sleep")
            {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(std::stoi(rest)));
                continue;
            }
            if (what == "rows")
            {
                const auto now = view();
                if (now && !now->lists.empty())
                    for (const auto& row : now->lists.front().rows)
                    {
                        std::string text = "  ";
                        for (const auto& cell : row.cells)
                            text += cell + " | ";
                        line(text);
                    }
                continue;
            }
            if (what == "wait" || what == "log" || what == "about")
            {
                const auto began = steady::now();
                std::string last;
                auto changed = began;
                bool stuck = false;
                std::optional<double> moved;
                bool matched = false;
                static_cast<void>(wait_for(
                    [&]
                    {
                        const auto now = view();
                        if (!now)
                            return false;
                        if (now->status != last)
                        {
                            last = now->status;
                            if (steady::now() - changed > 2s || changed == began)
                                line("  status: " + last);
                            changed = steady::now();
                        }
                        // A job that works shows its progress.
                        if (now->progress != moved)
                        {
                            moved = now->progress;
                            changed = steady::now();
                        }
                        stuck = steady::now() - changed > 90s;
                        matched =
                            what == "wait"
                                ? now->status.starts_with(rest)
                                : std::ranges::any_of(
                                      now->notes,
                                      [&](const plug::panel_note& each)
                                      {
                                          return each.id == what &&
                                                 each.text.find(rest) !=
                                                     std::string::npos;
                                      });
                        return matched || stuck;
                    },
                    what == "about" ? steady::duration(5s) : 15min));
                const bool seen = matched;
                const auto took =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        steady::now() - began)
                        .count();
                const auto now = view();
                line("  " + std::to_string(took) + " ms, status: " +
                     (now ? now->status : "none"));
                if (!seen)
                    return false;
                continue;
            }
            if (what == "set")
            {
                event.kind = plug::panel_event_kind::change;
                event.value = value;
            }
            else if (what == "select")
            {
                event.kind = plug::panel_event_kind::select;
                event.row = path;
                if (!wait_for(
                        [&]
                        {
                            const auto now = view();
                            return now && !now->lists.empty() &&
                                   !now->lists.front().rows.empty();
                        },
                        20s))
                {
                    line("the list is empty");
                    return false;
                }
            }
            else if (what == "press" || what == "row")
            {
                event.kind = plug::panel_event_kind::action;
                if (!value.empty())
                    event.value =
                        boost::json::serialize(boost::json::value(value));
                if (what == "row")
                    event.row = path;
                if (!wait_for(
                        [&]
                        {
                            const auto now = view();
                            return now &&
                                   std::ranges::any_of(
                                       now->actions, [&](const auto& each)
                                       { return each.id == name &&
                                                each.enabled; });
                        },
                        60s))
                {
                    line("the button is off; status: " + view()->status);
                    return false;
                }
            }
            else
            {
                line("no such step");
                return false;
            }
            panels->send_event(plugin_id, event);
            std::this_thread::sleep_for(700ms);
        }
        return true;
    };
    bool good = false;
    try
    {
        good = steps();
    }
    catch (const std::exception& error)
    {
        line(error.what());
    }

    std::promise<void> gone;
    service->shut_down([&] { gone.set_value(); });
    gone.get_future().wait_for(10s);
    hub.reset();
    guard.reset();
    slow_guard.reset();
    io.stop();
    slow.stop();
    io_thread.join();
    slow_thread.join();
    line(good ? "PASSED" : "FAILED");
    return good ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    try
    {
        return run({argv + 1, argv + argc});
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
