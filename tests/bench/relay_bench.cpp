//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How long Studio holds the bytes it relays between a network serial server
// and a network program, on an idle computer and on one that is busy with
// something else.
//
// The device is an RFC 2217 server that this program plays, Studio is a real
// `vss::studio` with an RFC 2217 client linked to an RFC 2217 listener, and the
// program is a TCP client of the listener. The device sends a numbered frame,
// the program answers it at once, and the device notes when the answer came.
// So one round is what the controller of a polled bus waits for, and it crosses
// Studio twice.
//
// It is a measurement and not a test: CTest does not run it, because a time
// must never decide whether a change passes.
//
//   vss_relay_bench [--rounds=N] [--gap-ms=N] [--load=N] [--viewer] [--nagle]
//                   [--flood] [--busy=N] [--device=HOST:PORT]
//                   [--normal-priority]
//
//   --load=N   N threads of normal priority that never stop computing, as the
//              compilers of a build are. The device and the program run above
//              them, so what is late is what Studio held.
//   --busy=N   The threads compute for N percent of each second and rest for
//              the remainder, all at the same time: an ordinary computer that
//              does something now and then.
//   --device=HOST:PORT
//              Plays only Studio and the program, for a device that something
//              else plays and measures, until that device disconnects.
//   --viewer   Reads the traffic log over and over, as a window or an agent
//              does, from a thread of normal priority.
//   --flood    With or without --load: two linked loopback ports that send each
//              other's bytes back for ever, for three seconds. Prints what went
//              through and how far the event dispatcher fell behind.
//   --normal-priority
//              The threads of Studio get no higher priority
//              (`hub_options::prompt_io`).
//   --nagle    The device sends each frame in two parts and leaves Nagle's
//              algorithm on, as a small serial server may.
//

#include "measuring_thread.hpp"
#include "precise_wait.hpp"

#include <vss/ports/listen_transport.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/studio/studio.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iostream>
#include <latch>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

using namespace std::chrono_literals;
using clock_type = std::chrono::steady_clock;
using tcp = boost::asio::ip::tcp;

struct arguments
{
    std::size_t rounds = 500;
    std::size_t gap_ms = 20;
    std::size_t load = 0;
    std::size_t busy = 100;
    std::string device;
    bool viewer = false;
    bool nagle = false;
    bool flood = false;
    bool normal_priority = false;
};

arguments parse(int argc, char** argv)
{
    arguments out;
    const auto number =
        [](std::string_view text, std::string_view key, std::size_t& value)
    {
        if (!text.starts_with(key))
            return false;
        value = static_cast<std::size_t>(
            std::stoul(std::string(text.substr(key.size()))));
        return true;
    };
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view text = argv[index];
        if (text == "--viewer")
            out.viewer = true;
        else if (text == "--nagle")
            out.nagle = true;
        else if (text == "--flood")
            out.flood = true;
        else if (text == "--normal-priority")
            out.normal_priority = true;
        else if (text.starts_with("--device="))
            out.device = text.substr(std::string_view("--device=").size());
        else if (!number(text, "--rounds=", out.rounds) &&
                 !number(text, "--gap-ms=", out.gap_ms) &&
                 !number(text, "--load=", out.load) &&
                 !number(text, "--busy=", out.busy))
            throw std::invalid_argument("unknown argument: " +
                                        std::string(text));
    }
    return out;
}

/// The size of a frame, `<dddddd>`.
constexpr std::size_t frame_size = 8;

/// Finds the frames `<dddddd>` in a stream, however it was cut up.
class frame_scanner
{
public:
    template <class Seen>
    void feed(const char* data, std::size_t count, Seen&& seen)
    {
        pending_.append(data, count);
        for (;;)
        {
            const auto open = pending_.find('<');
            if (open == std::string::npos)
            {
                pending_.clear();
                return;
            }
            if (pending_.size() < open + frame_size)
            {
                pending_.erase(0, open);
                return;
            }
            seen(std::string_view(pending_).substr(open, frame_size));
            pending_.erase(0, open + frame_size);
        }
    }

private:
    std::string pending_;
};

std::string frame(std::size_t number)
{
    return '<' + std::to_string(1'000'000 + number).substr(1) + '>';
}

double milliseconds(clock_type::duration span)
{
    return std::chrono::duration<double, std::milli>(span).count();
}

void report(const char* what, std::vector<double> times, std::size_t lost)
{
    std::sort(times.begin(), times.end());
    if (times.empty())
    {
        std::cout << "RELAY " << what << " n=0\n";
        return;
    }
    const auto at = [&](std::size_t per_mille)
    { return times[(times.size() - 1) * per_mille / 1000]; };
    // What a bus controller that waits 48 ms for an answer has left for it.
    const auto late = std::count_if(times.begin(), times.end(),
                                    [](double time) { return time > 35.0; });
    std::cout << "RELAY " << what << " n=" << times.size()
              << " unit=ms p50=" << at(500) << " p95=" << at(950)
              << " p99=" << at(990) << " max=" << times.back()
              << " over_35ms=" << late << " lost=" << lost << "\n";
}

/// Starts `count` threads of normal priority that compute until told to stop.
/// They rest for the part of each second that `busy` percent leaves.
void add_load(std::vector<std::thread>& threads, std::size_t count,
              std::size_t busy, const std::atomic<bool>& stopping)
{
    const auto begin = clock_type::now();
    const auto work = std::chrono::milliseconds(busy * 10);
    const auto compute = [&stopping, busy, begin, work]
    {
        volatile std::uint64_t value = 1;
        for (std::uint64_t turn = 0; !stopping.load(std::memory_order_relaxed);
             ++turn)
        {
            if (busy < 100 && turn % 4096 == 0)
            {
                const auto into = (clock_type::now() - begin) % 1s;
                if (into >= work)
                    std::this_thread::sleep_for(1s - into);
            }
            value = value * 6364136223846793005U + 1442695040888963407U;
        }
    };
    for (std::size_t index = 0; index < count; ++index)
        threads.emplace_back(compute);
}

int run_flood(std::size_t load)
{
    vss::studio app;
    auto& engine = app.engine();
    std::vector<std::shared_ptr<vss::endpoint>> ports;
    for (const char* name : {"a", "b"})
    {
        const auto added = engine.add_endpoint(
            name, vss::endpoint_kind::virtual_port,
            vss::loopback_transport::create(engine.executor(), name));
        if (!added)
            return EXIT_FAILURE;
        ports.push_back(*added);
    }
    if (!engine.connect(ports[0]->id(), ports[1]->id()))
        return EXIT_FAILURE;
    for (int index = 0; index < 64; ++index)
        ports[0]->write(vss::byte_buffer(256, 0x55));
    std::atomic<bool> stopping{false};
    std::vector<std::thread> others;
    add_load(others, load, 100, stopping);
    std::size_t deepest = 0;
    std::size_t last = 0;
    const auto end = clock_type::now() + 3s;
    while (clock_type::now() < end)
    {
        std::this_thread::sleep_for(10ms);
        last = engine.dispatch_queue_depth();
        deepest = std::max(deepest, last);
    }
    stopping = true;
    for (auto& other : others)
        other.join();
    const auto stats = ports[0]->stats();
    std::cout << "FLOOD bytes=" << stats.bytes_rx << " reads=" << stats.read_ops
              << " events_waiting_max=" << deepest
              << " events_waiting_end=" << last << "\n";
    return EXIT_SUCCESS;
}

/// Studio and a program that answers every frame, for a device elsewhere.
int run_for_device(const std::string& device)
{
    vss::studio app;
    const auto client = app.attach_serial("device", "rfc2217://" + device);
    const auto server =
        app.attach_serial("net-in", "rfc2217-listen://127.0.0.1:0");
    if (!client || !server || !app.connect("device", "net-in"))
        return EXIT_FAILURE;
    const auto address =
        vss::parse_listen_uri(app.advertised_path((*server)->id()));
    if (!address)
        return EXIT_FAILURE;
    boost::asio::io_context io;
    tcp::socket program(io);
    program.connect(
        tcp::endpoint(boost::asio::ip::address_v4::loopback(), address->port));
    program.set_option(tcp::no_delay(true));
    std::thread answering(
        [&program]
        {
            vss_bench::raise_measuring_thread();
            frame_scanner scanner;
            std::array<char, 1024> buffer{};
            boost::system::error_code ec;
            while (!ec)
            {
                const std::size_t count =
                    program.read_some(boost::asio::buffer(buffer), ec);
                scanner.feed(buffer.data(), count,
                             [&](std::string_view text)
                             {
                                 boost::asio::write(
                                     program, boost::asio::buffer(text), ec);
                             });
            }
        });
    while ((*client)->is_open())
        std::this_thread::sleep_for(100ms);
    boost::system::error_code ignored;
    program.shutdown(tcp::socket::shutdown_both, ignored);
    answering.join();
    return EXIT_SUCCESS;
}

int run(const arguments& wanted)
{
    boost::asio::io_context io;
    const auto local = boost::asio::ip::address_v4::loopback();
    tcp::acceptor acceptor(io, tcp::endpoint(local, 0));

    vss::studio_options options;
    options.hub.prompt_io = !wanted.normal_priority;
    vss::studio app(options);
    const auto client = app.attach_serial(
        "device", "rfc2217://127.0.0.1:" +
                      std::to_string(acceptor.local_endpoint().port()));
    const auto server =
        app.attach_serial("net-in", "rfc2217-listen://127.0.0.1:0");
    if (!client || !server || !app.connect("device", "net-in"))
    {
        std::cerr << "the setup did not open\n";
        return EXIT_FAILURE;
    }
    tcp::socket device(io);
    acceptor.accept(device);
    device.set_option(tcp::no_delay(!wanted.nagle));
    // IAC DO COM-PORT, IAC WILL COM-PORT: the device offers RFC 2217.
    boost::asio::write(
        device, boost::asio::buffer(std::string("\xFF\xFD\x2C\xFF\xFB\x2C")));

    const auto address =
        vss::parse_listen_uri(app.advertised_path((*server)->id()));
    if (!address)
        return EXIT_FAILURE;
    tcp::socket program(io);
    program.connect(tcp::endpoint(local, address->port));
    program.set_option(tcp::no_delay(true));
    std::this_thread::sleep_for(500ms);

    std::vector<std::atomic<clock_type::rep>> sent(wanted.rounds);
    std::vector<std::atomic<clock_type::rep>> arrived(wanted.rounds);
    std::vector<std::atomic<clock_type::rep>> answered(wanted.rounds);
    const auto stamp = []
    { return clock_type::now().time_since_epoch().count(); };
    std::atomic<bool> stopping{false};

    // Reads frames from `socket` until it is closed.
    std::latch ready{3};
    const auto read_frames = [&ready](tcp::socket& socket, auto seen)
    {
        vss_bench::raise_measuring_thread();
        ready.count_down();
        frame_scanner scanner;
        std::array<char, 1024> buffer{};
        boost::system::error_code ec;
        for (;;)
        {
            const std::size_t count =
                socket.read_some(boost::asio::buffer(buffer), ec);
            if (ec)
                return;
            scanner.feed(buffer.data(), count, seen);
        }
    };
    std::thread program_thread(
        read_frames, std::ref(program),
        [&](std::string_view text)
        {
            const std::size_t number = std::stoul(std::string(text.substr(1)));
            if (number >= wanted.rounds)
                return;
            arrived[number] = stamp();
            boost::system::error_code ignored;
            boost::asio::write(program, boost::asio::buffer(text), ignored);
        });
    std::thread device_thread(read_frames, std::ref(device),
                              [&](std::string_view text)
                              {
                                  const std::size_t number =
                                      std::stoul(std::string(text.substr(1)));
                                  if (number < wanted.rounds)
                                      answered[number] = stamp();
                              });

    std::latch loaded{1};
    std::thread sender(
        [&]
        {
            vss_bench::raise_measuring_thread();
            ready.count_down();
            loaded.wait();
            const vss_bench::timer_period_scope fine;
            auto due = clock_type::now();
            boost::system::error_code ignored;
            for (std::size_t number = 0; number < wanted.rounds; ++number)
            {
                vss_bench::precise_wait_until(due);
                due += std::chrono::milliseconds(wanted.gap_ms);
                const std::string text = frame(number);
                if (wanted.nagle)
                {
                    boost::asio::write(device, boost::asio::buffer(text, 4),
                                       ignored);
                    vss_bench::precise_wait_until(clock_type::now() + 5ms);
                    sent[number] = stamp();
                    boost::asio::write(device, boost::asio::buffer(text) + 4,
                                       ignored);
                }
                else
                {
                    sent[number] = stamp();
                    boost::asio::write(device, boost::asio::buffer(text),
                                       ignored);
                }
            }
            // What is still on its way gets as long as a stall may last.
            vss_bench::precise_wait_until(clock_type::now() + 3s);
        });
    // The load starts once the threads that measure have their priority: a
    // thread that starts on a busy computer waits for its first turn.
    ready.wait();
    std::vector<std::thread> others;
    add_load(others, wanted.load, wanted.busy, stopping);
    if (wanted.viewer)
        others.emplace_back(
            [&]
            {
                while (!stopping.load())
                {
                    static_cast<void>(app.engine().traffic());
                    std::this_thread::sleep_for(1ms);
                }
            });

    loaded.count_down();
    sender.join();
    // What Studio shows for the same time, when the run is under a minute.
    for (const auto& port : {*client, *server})
        std::cout << "SHOWN " << port->name() << " worst_ms="
                  << milliseconds(
                         port->stats().worst_delay.value_or(0us))
                  << "\n";
    stopping = true;
    boost::system::error_code ignored;
    device.shutdown(tcp::socket::shutdown_both, ignored);
    program.shutdown(tcp::socket::shutdown_both, ignored);
    program_thread.join();
    device_thread.join();
    for (auto& other : others)
        other.join();

    std::vector<double> one_way;
    std::vector<double> round;
    for (std::size_t number = 0; number < wanted.rounds; ++number)
    {
        const auto since = [&](clock_type::rep then)
        { return milliseconds(clock_type::duration(then - sent[number])); };
        if (arrived[number] != 0)
            one_way.push_back(since(arrived[number]));
        if (answered[number] != 0)
            round.push_back(since(answered[number]));
    }
    const std::size_t lost_one_way = wanted.rounds - one_way.size();
    const std::size_t lost_round = wanted.rounds - round.size();
    report("device_to_program", std::move(one_way), lost_one_way);
    report("round_trip", std::move(round), lost_round);
    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char** argv)
{
    try
    {
        const arguments wanted = parse(argc, argv);
        if (!wanted.device.empty())
            return run_for_device(wanted.device);
        return wanted.flood ? run_flood(wanted.load) : run(wanted);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << "\n";
        return EXIT_FAILURE;
    }
}
