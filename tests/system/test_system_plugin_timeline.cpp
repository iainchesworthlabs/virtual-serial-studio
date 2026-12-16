//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The extension point `timeline.load` (`make_timeline_point`) on its own.  A
// test makes the handler with a hand-made `extension_context`, as the
// generator test does, writes a recording into a scratch folder with
// `recording_writer`, and reads the replayed bytes back at a mock port of a
// real hub.  Nothing here starts a process.
//
// An instance of kind fixture is played through the fixture owner's own
// functions: the rig's owner delivers bytes as the device would, with
// `mock_endpoint::inject_read`, which is how Studio's `inject_data` reaches a
// mock port, and the test reads them at the far end of a link.
//

#include "support/test_support.hpp"

#include <vss/core/error.hpp>
#include <vss/core/transport.hpp>
#include <vss/plugin/api_capture.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/fixture_point.hpp>
#include <vss/plugin/host/generator_point.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/host/recording.hpp>
#include <vss/plugin/host/timeline_point.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/thread_pool.hpp>

#include "scratch_directory.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using vss::plugin::api_errc;
using vss::plugin::api_message;
using vss::plugin::encode_as;
using vss::plugin::error_message;
using vss::plugin::extension_kind;
using vss::plugin::extension_point;
using vss::plugin::ok_message;
using vss::plugin::permission;
using vss::plugin::timeline_done_message;
using vss::plugin::timeline_load_message;
using vss::plugin::timeline_outcome;
using vss::plugin::host::extension_context;
using vss::plugin::host::instance_spec;
using vss::plugin::host::make_timeline_point;
using vss::plugin::host::plugin_instances;
using vss::plugin::host::recording_options;
using vss::plugin::host::recording_writer;
using vss::plugin::host::timeline_point;
using vss::testkit::wait_until;
using vss_test_support::add_loopback;
using vss_test_support::add_mock;
using vss_test_support::mock_endpoint;
using vss_test_support::scratch_directory;
using vss_test_support::start_hub;
using namespace std::chrono_literals;

namespace
{

namespace fs = std::filesystem;

constexpr std::string_view port_name = "port-a";
/// A loopback port, which can show a break to its program.
constexpr std::string_view loop_name = "port-b";
/// A port that cannot show a break to its program.
constexpr std::string_view deaf_name = "port-c";
constexpr std::uint64_t instance_number = 3;
/// A mock port at the far end of a link from `port_name`.
constexpr std::string_view far_name = "port-far";
/// The number of an instance of kind fixture, which stands at `port_name`.
constexpr std::uint64_t fixture_number = 4;

/// A transport with the default of every optional part: it takes bytes, and it
/// has no way to show a break.
class deaf_transport final : public vss::transport
{
public:
    explicit deaf_transport(const vss::transport::executor_type& executor)
        : executor_(executor)
    {
    }

    std::string describe() const override { return "deaf transport"; }
    bool is_open() const override { return open_; }

    void async_read_some(boost::asio::mutable_buffer,
                         io_handler handler) override
    {
        parked_ = std::move(handler);
    }

    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override
    {
        const std::size_t size = buffer.size();
        {
            std::lock_guard lock(mutex_);
            written_.append(static_cast<const char*>(buffer.data()), size);
        }
        boost::asio::post(executor_, [handler = std::move(handler), size]
                          { handler({}, size); });
    }

    void close() override
    {
        open_ = false;
        abort_read();
    }
    void cancel() override { abort_read(); }

    std::string written() const
    {
        std::lock_guard lock(mutex_);
        return written_;
    }

private:
    void abort_read()
    {
        if (!parked_)
            return;
        boost::asio::post(
            executor_, [handler = std::move(parked_)]
            { handler(boost::asio::error::operation_aborted, 0); });
        parked_ = nullptr;
    }

    vss::transport::executor_type executor_;
    io_handler parked_;
    mutable std::mutex mutex_;
    std::string written_;
    bool open_ = true;
};

api_message ok_reply()
{
    api_message reply;
    reply.body = ok_message{};
    reply.op = std::string(vss::plugin::op_of(reply.body));
    return reply;
}

extension_point point_for(extension_kind kind, std::string_view id)
{
    extension_point point;
    point.kind = kind;
    point.id = std::string(id);
    point.max_instances = 4;
    return point;
}

/// Writes a recording of one place named `place`: `rx` chunks at the given
/// times, and one `tx` chunk that a replay must not play.
fs::path write_recording(const fs::path& folder, std::string place,
                         const std::vector<std::uint64_t>& times,
                         const std::vector<std::string>& chunks)
{
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::move(place);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    std::string detail;
    auto writer = recording_writer::open(folder, std::move(options), &detail);
    REQUIRE(writer.has_value());
    for (std::size_t i = 0; i < times.size(); ++i)
    {
        const vss::byte_buffer bytes(chunks[i].begin(), chunks[i].end());
        REQUIRE(writer->add_data(0, times[i], vss::data_direction::rx, bytes));
    }
    const std::string sent = "not played";
    const vss::byte_buffer out(sent.begin(), sent.end());
    REQUIRE(writer->add_data(0, times.empty() ? 0 : times.back(),
                             vss::data_direction::tx, out));
    REQUIRE(writer->finish().has_value());
    return folder;
}

api_message load_of(std::string recording, std::string place, double scale,
                    std::uint64_t instance = instance_number,
                    std::uint64_t id = 1, bool include_sent = false,
                    std::string source_place = {})
{
    timeline_load_message body;
    body.include_sent = include_sent;
    body.source_place = std::move(source_place);
    body.instance = instance;
    body.recording = std::move(recording);
    body.place = std::move(place);
    body.time_scale = scale;
    auto encoded = encode_as(body, id);
    REQUIRE(encoded.has_value());
    return std::move(encoded).value();
}

struct answered
{
    std::uint64_t re = 0;
    api_message message{};
};

struct rig
{
    explicit rig(std::vector<permission> granted = {permission::ports_write})
        : hub(start_hub()), first(add_mock(*hub, std::string(port_name))),
          distant(add_mock(*hub, std::string(far_name))),
          loop(add_loopback(*hub, std::string(loop_name))),
          deaf_wire(std::make_shared<deaf_transport>(hub->executor())),
          deaf(*hub->add_endpoint(std::string(deaf_name),
                                  vss::endpoint_kind::virtual_port,
                                  deaf_wire)),
          data(scratch.path() / "data"),
          instances(std::make_shared<plugin_instances>(
              std::vector<extension_point>{
                  point_for(extension_kind::generator, "replay"),
                  point_for(extension_kind::adapter, "other"),
                  point_for(extension_kind::fixture, "device")},
              [this](api_message message,
                     plugin_instances::answer_handler on_answer)
              {
                  creates.push_back({std::move(message), std::move(on_answer)});
              }))
    {
        fs::create_directories(data);
        extension_context context;
        context.plugin_id = "com.example.replay";
        context.plugin_name = "Replay";
        context.plugin_version = "1.0.0";
        context.granted = std::move(granted);
        context.data_directory = data;
        context.instances = instances;
        context.executor = io.get_executor();
        context.link.answer = [this](std::uint64_t re, api_message message)
        { answers.push_back(answered{re, std::move(message)}); };
        context.link.notify = [this](const api_message& message)
        { notified.push_back(message); };
        context.link.request =
            [](const api_message&,
               const vss::plugin::host::plugin_link::answer_handler&,
               std::chrono::milliseconds) {};
        handler = make_timeline_point(
            context,
            [this](std::string_view name) -> std::shared_ptr<vss::endpoint>
            {
                if (name == port_name)
                    return first.endpoint;
                if (name == deaf_name)
                    return deaf;
                return name == loop_name ? loop : nullptr;
            },
            slow.get_executor(), fixture_owner());
    }

    /// What the program does for a fixture at `port_name`: the bytes arrive at
    /// the port as the device sent them, and a break is only noted.
    vss::plugin::host::fixture_owner fixture_owner()
    {
        vss::plugin::host::fixture_owner owner;
        owner.place_of =
            [](std::uint64_t instance) -> std::optional<std::string>
        {
            if (instance == fixture_number)
                return std::string(port_name);
            return std::nullopt;
        };
        owner.may_act = [](std::uint64_t, std::string_view place)
        { return place == port_name; };
        owner.write = [this](std::string_view place,
                             vss::byte_buffer bytes) -> vss::error_code
        {
            if (place != port_name)
                return make_error_code(vss::errc::not_found);
            const std::string text(bytes.begin(), bytes.end());
            {
                std::lock_guard lock(fixture_mutex);
                fixture_writes += text;
            }
            first.inject_read(text);
            return {};
        };
        owner.serial_break = [this](std::string_view,
                                    std::uint64_t duration_us) -> vss::error_code
        {
            std::lock_guard lock(fixture_mutex);
            fixture_breaks.push_back(duration_us);
            return {};
        };
        return owner;
    }

    rig(const rig&) = delete;
    rig& operator=(const rig&) = delete;

    ~rig()
    {
        handler.reset();
        slow.join();
    }

    void pump()
    {
        io.poll();
        io.restart();
    }

    void have(instance_spec spec)
    {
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

    static instance_spec fixture_instance()
    {
        instance_spec spec;
        spec.instance = fixture_number;
        spec.kind = extension_kind::fixture;
        spec.type = "device";
        spec.params = "{}";
        return spec;
    }

    static instance_spec replay_instance()
    {
        instance_spec spec;
        spec.instance = instance_number;
        spec.kind = extension_kind::generator;
        spec.type = "replay";
        spec.params = "{}";
        return spec;
    }

    /// Offers the request and runs the strand until it is answered.
    answered ask(const api_message& message)
    {
        const std::size_t before = answers.size();
        REQUIRE(handler->take(message));
        REQUIRE(wait_until(
            [&]
            {
                pump();
                return answers.size() > before;
            },
            20000ms));
        return answers.back();
    }

    static bool is_ok(const answered& reply)
    {
        return std::holds_alternative<ok_message>(reply.message.body);
    }

    static bool is_error(const answered& reply, api_errc code)
    {
        const auto* body = std::get_if<error_message>(&reply.message.body);
        return body != nullptr && body->value == to_string(code);
    }

    /// The `timeline.done` notifications that the handler has sent so far.
    std::vector<timeline_done_message> dones() const
    {
        std::vector<timeline_done_message> out;
        for (const api_message& each : notified)
        {
            if (each.op != timeline_done_message::op())
                continue;
            const auto read = vss::plugin::decode_as<timeline_done_message>(each);
            REQUIRE(read.has_value());
            out.push_back(*read);
        }
        return out;
    }

    /// Runs the strand for a while, so that a notification that is wrongly
    /// sent late would be seen.
    void settle()
    {
        const auto end = std::chrono::steady_clock::now() + 150ms;
        while (std::chrono::steady_clock::now() < end)
        {
            pump();
            std::this_thread::sleep_for(5ms);
        }
    }

    bool arrived(std::size_t size)
    {
        return wait_until(
            [&]
            {
                pump();
                return first.written().size() >= size;
            },
            20000ms);
    }

    boost::asio::io_context io{};
    scratch_directory scratch{};
    std::shared_ptr<vss::hub> hub;
    mock_endpoint first;
    mock_endpoint distant;
    std::shared_ptr<vss::endpoint> loop;
    std::shared_ptr<deaf_transport> deaf_wire;
    std::shared_ptr<vss::endpoint> deaf;
    fs::path data;
    struct created
    {
        api_message message{};
        plugin_instances::answer_handler handler;
    };
    std::vector<created> creates{};
    std::shared_ptr<plugin_instances> instances;
    std::vector<answered> answers{};
    std::vector<api_message> notified{};
    boost::asio::thread_pool slow{1};
    std::mutex fixture_mutex{};
    std::string fixture_writes{};
    std::vector<std::uint64_t> fixture_breaks{};
    std::unique_ptr<timeline_point> handler;
};

} // namespace

TEST_CASE("timeline.load plays the received bytes of a recording onto a port")
{
    rig r;
    write_recording(r.data / "recordings" / "one", std::string(port_name),
                    {0, 1'000'000, 2'000'000}, {"abc", "de", "f"});
    r.have(rig::replay_instance());
    const auto reply = r.ask(load_of("recordings/one", std::string(port_name),
                                     1.0));
    REQUIRE(rig::is_ok(reply));
    REQUIRE(r.arrived(6));
    const auto got = r.first.written();
    REQUIRE_EQ(std::string(got.begin(), got.end()), std::string("abcdef"));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE_EQ(r.handler->counts().chunks, std::uint64_t{3});
    REQUIRE_EQ(r.handler->counts().bytes, std::uint64_t{6});
    REQUIRE_EQ(r.handler->playing(), std::size_t{0});
}

TEST_CASE("timeline.load never writes a chunk before its time, and scales it")
{
    rig r;
    write_recording(r.data / "recordings" / "slow", std::string(port_name),
                    {0, 100'000'000}, {"a", "b"});
    r.have(rig::replay_instance());
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/slow", std::string(port_name), 2.0))));
    REQUIRE(r.arrived(2));
    const auto took = std::chrono::steady_clock::now() - start;
    // 100 ms recorded, at scale 2: 200 ms.
    REQUIRE(took >= 190ms);
}

TEST_CASE("timeline.load refuses what it cannot play")
{
    rig r;
    write_recording(r.data / "recordings" / "one", std::string(port_name), {0},
                    {"a"});
    r.have(rig::replay_instance());

    // A recording that is not there.
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/none", std::string(port_name), 1.0)),
        api_errc::refused));
    // A port the owner does not have.
    REQUIRE(rig::is_error(r.ask(load_of("recordings/one", "nothing", 1.0)),
                          api_errc::refused));
    // An instance the plugin does not hold.
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/one", std::string(port_name), 1.0, 99)),
        api_errc::refused));
    REQUIRE_EQ(r.handler->counts().started, std::uint64_t{0});
}

TEST_CASE("timeline.load needs the permission to write to ports")
{
    rig r{std::vector<permission>{}};
    write_recording(r.data / "recordings" / "one", std::string(port_name), {0},
                    {"a"});
    r.have(rig::replay_instance());
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/one", std::string(port_name), 1.0)),
        api_errc::not_granted));
}

TEST_CASE("timeline.load answers busy for an instance that is playing")
{
    rig r;
    write_recording(r.data / "recordings" / "long", std::string(port_name),
                    {0, 5'000'000'000}, {"a", "b"});
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/long", std::string(port_name), 1.0))));
    REQUIRE_EQ(r.handler->playing(), std::size_t{1});
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/long", std::string(port_name), 1.0, 3, 2)),
        api_errc::busy));
    r.handler->plugin_gone();
    REQUIRE_EQ(r.handler->playing(), std::size_t{0});
}

TEST_CASE("a replay keeps the chunk boundaries and times of the recording")
{
    // Whole frames in one chunk (as a network adapter delivers them: one
    // frame, then two frames together) followed by one frame that a serial
    // port delivered a byte at a time, 10 ms apart.
    const std::vector<std::string> chunks{
        std::string("\x01\x03\x00\x02\xAA\xBB", 6),
        std::string("\x01\x03\x00\x02\xAA\xBB\x01\x03\x00\x02\xCC\xDD", 12),
        "\x11", "\x03", std::string(1, '\0'), "\x02", "\xEE", "\xFF"};
    const std::vector<std::uint64_t> times{0,          5'000'000,  20'000'000,
                                           30'000'000, 40'000'000, 50'000'000,
                                           60'000'000, 70'000'000};
    rig r;
    const fs::path folder = write_recording(
        r.data / "recordings" / "mixed", std::string(port_name), times, chunks);

    // The recording itself holds one line for each chunk, with its time.
    std::string detail;
    const auto read = vss::plugin::host::read_recording(folder, &detail);
    REQUIRE(read.has_value());
    auto place = read->open_place(0);
    REQUIRE(place.has_value());
    std::size_t index = 0;
    for (;;)
    {
        auto next = place->next();
        REQUIRE(next.has_value());
        const auto& found = *next;
        if (!found.has_value())
            break;
        const auto& event = *found;
        if (event.direction != vss::data_direction::rx)
            continue;
        REQUIRE(index < chunks.size());
        REQUIRE_EQ(event.t_ns, times[index]);
        REQUIRE_EQ(event.bytes.size(), chunks[index].size());
        ++index;
    }
    REQUIRE_EQ(index, chunks.size());

    // The replay hands the port one write for each chunk, none merged or
    // split, and the bytes arrive in order.
    r.have(rig::replay_instance());
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/mixed", std::string(port_name), 1.0))));
    std::string all;
    for (const std::string& chunk : chunks)
        all += chunk;
    REQUIRE(r.arrived(all.size()));
    const auto took = std::chrono::steady_clock::now() - start;
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE_EQ(r.handler->counts().chunks, std::uint64_t{chunks.size()});
    REQUIRE_EQ(r.handler->counts().bytes, std::uint64_t{all.size()});
    REQUIRE_EQ(r.first.written(), all);
    // Never early: the last chunk was recorded at 70 ms.
    REQUIRE(took >= 65ms);
}

TEST_CASE("a replay is read as it plays, so a recording larger than the read "
          "ahead is played whole")
{
    rig r;
    const fs::path folder = r.data / "recordings" / "big";
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::string(port_name);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    // 3000 chunks of 1000 bytes: nearly 3 MiB, more than two reads of the
    // read ahead, the bytes of each chunk telling which chunk it is.
    std::string all;
    for (std::size_t i = 0; i < 3000; ++i)
    {
        const std::string chunk(1000, static_cast<char>('a' + i % 26));
        all += chunk;
        const vss::byte_buffer bytes(chunk.begin(), chunk.end());
        REQUIRE(writer->add_data(0, i * 1000, vss::data_direction::rx, bytes));
    }
    REQUIRE(writer->finish().has_value());
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/big", std::string(port_name), 1.0))));
    REQUIRE(r.arrived(all.size()));
    REQUIRE_EQ(r.first.written(), all);
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE_EQ(r.handler->counts().chunks, std::uint64_t{3000});
    REQUIRE_EQ(r.handler->counts().read_errors, std::uint64_t{0});
}

TEST_CASE("a replay plays the bytes the place sent when asked to")
{
    rig r;
    const fs::path folder = r.data / "recordings" / "both-ways";
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::string(port_name);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    const std::string in = "in";
    const std::string out = "out";
    REQUIRE(writer->add_data(0, 1'000, vss::data_direction::rx,
                             vss::byte_buffer(in.begin(), in.end())));
    REQUIRE(writer->add_data(0, 2'000, vss::data_direction::tx,
                             vss::byte_buffer(out.begin(), out.end())));
    REQUIRE(writer->finish().has_value());
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/both-ways",
                                     std::string(port_name), 1.0,
                                     instance_number, 1, true))));
    // The port has the bytes only once its strand has taken them.
    REQUIRE(r.arrived(in.size() + out.size()));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    const auto counts = r.handler->counts();
    REQUIRE_EQ(r.first.written(), in + out);
    REQUIRE_EQ(counts.chunks, std::uint64_t{2});
    REQUIRE_EQ(counts.sent_skipped, std::uint64_t{0});
}

TEST_CASE("a replay counts what it does not play")
{
    rig r;
    const fs::path folder = r.data / "recordings" / "mixed-kinds";
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::string(port_name);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    const std::string in = "in";
    const std::string out = "out";
    REQUIRE(writer->add_data(0, 1'000, vss::data_direction::rx,
                             vss::byte_buffer(in.begin(), in.end())));
    REQUIRE(writer->add_data(0, 2'000, vss::data_direction::tx,
                             vss::byte_buffer(out.begin(), out.end())));
    REQUIRE(writer->add_fault(0, 3'000, "framing"));
    vss::control_lines lines;
    lines.set(vss::control_line::cts, true);
    REQUIRE(writer->add_line(0, 4'000, lines, lines));
    REQUIRE(writer->finish().has_value());
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/mixed-kinds", std::string(port_name), 1.0))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    const auto counts = r.handler->counts();
    REQUIRE_EQ(r.first.written(), in);
    REQUIRE_EQ(counts.sent_skipped, std::uint64_t{1});
    REQUIRE_EQ(counts.faults_skipped, std::uint64_t{1});
    // The line change is played where the port follows lines and counted as
    // skipped where it does not: either way it is counted.
    REQUIRE_EQ(counts.line_changes + counts.lines_skipped, std::uint64_t{1});
}

namespace
{

/// A recording of one place: "AB", a break of `length_ns` received at 5 ms,
/// and "CD" at 40 ms.
fs::path write_break_recording(const fs::path& folder, std::string place,
                               std::uint64_t length_ns, bool measured,
                               vss::data_direction break_direction)
{
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::move(place);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    const std::string first = "AB";
    const std::string last = "CD";
    REQUIRE(writer->add_data(0, 0, vss::data_direction::rx,
                             vss::byte_buffer(first.begin(), first.end())));
    REQUIRE(
        writer->add_break(0, 5'000'000, break_direction, length_ns, measured));
    REQUIRE(writer->add_data(0, 40'000'000, vss::data_direction::rx,
                             vss::byte_buffer(last.begin(), last.end())));
    REQUIRE(writer->finish().has_value());
    return folder;
}

std::vector<vss::endpoint_event>
breaks_seen(const vss_test_support::event_recorder& events)
{
    std::vector<vss::endpoint_event> out;
    for (const auto& event : events.snapshot())
        if (event.kind == vss::event_kind::line_break)
            out.push_back(event);
    return out;
}

} // namespace

TEST_CASE("a replay begins a break at its time and ends it after its length")
{
    rig r;
    vss_test_support::event_recorder events;
    r.hub->subscribe({}, [events](const vss::endpoint_event& e)
                     { events.record(e); });
    write_break_recording(r.data / "recordings" / "dmx", std::string(loop_name),
                          20'000'000, true, vss::data_direction::rx);
    r.have(rig::replay_instance());
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/dmx", std::string(loop_name), 1.0))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return breaks_seen(events).size() >= 2;
        },
        20000ms));
    const auto seen = breaks_seen(events);
    REQUIRE_EQ(seen.size(), std::size_t{2});
    REQUIRE(seen[0].phase == vss::break_phase::begin);
    REQUIRE(seen[1].phase == vss::break_phase::end);
    REQUIRE_EQ(seen[1].duration.count(), std::int64_t{20'000'000});
    REQUIRE(seen[1].measured);
    // Never early: it begins at 5 ms and ends 20 ms after that.
    const auto ended = seen[1].when - start;
    REQUIRE(ended >= 24ms);
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE_EQ(r.handler->counts().breaks, std::uint64_t{1});
    REQUIRE_EQ(r.handler->counts().breaks_not_played, std::uint64_t{0});
    REQUIRE_EQ(r.handler->counts().faults_skipped, std::uint64_t{0});
}

TEST_CASE(
    "a replay counts a break that a port cannot show, and keeps the bytes")
{
    rig r;
    write_break_recording(r.data / "recordings" / "dmx2",
                          std::string(deaf_name), 20'000'000, true,
                          vss::data_direction::rx);
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/dmx2", std::string(deaf_name), 1.0))));
    // The port has no way to show a break, so the begin is refused and
    // counted, and the bytes around it are still written.
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().breaks_not_played >= 1 &&
                   r.handler->counts().finished == 1 &&
                   r.deaf_wire->written().size() >= 4;
        },
        20000ms));
    REQUIRE_EQ(r.deaf_wire->written(), std::string("ABCD"));
    REQUIRE_EQ(r.handler->counts().breaks, std::uint64_t{1});
    REQUIRE_EQ(r.handler->counts().breaks_not_played, std::uint64_t{1});
}

TEST_CASE(
    "a replay plays a break that was not measured for one character at least")
{
    rig r;
    vss_test_support::event_recorder events;
    r.hub->subscribe({}, [events](const vss::endpoint_event& e)
                     { events.record(e); });
    // One nanosecond, which no port could hold: the replay makes it one
    // character of the port's format, 115200 8N1 by default (about 87 us).
    write_break_recording(r.data / "recordings" / "short",
                          std::string(loop_name), 1, false,
                          vss::data_direction::rx);
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/short", std::string(loop_name), 1.0))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return breaks_seen(events).size() >= 2;
        },
        20000ms));
    const auto seen = breaks_seen(events);
    REQUIRE(!seen[1].measured);
    REQUIRE(seen[1].duration.count() >= 80'000);
}

TEST_CASE("a replay plays the breaks the place sent only when asked to")
{
    rig r;
    vss_test_support::event_recorder events;
    r.hub->subscribe({}, [events](const vss::endpoint_event& e)
                     { events.record(e); });
    write_break_recording(r.data / "recordings" / "sent",
                          std::string(loop_name), 1'000'000, true,
                          vss::data_direction::tx);
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/sent", std::string(loop_name), 1.0))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE(breaks_seen(events).empty());
    REQUIRE_EQ(r.handler->counts().sent_skipped, std::uint64_t{1});
    REQUIRE_EQ(r.handler->counts().breaks, std::uint64_t{0});
}

// -- the place of the recording -------------------------------------------------

namespace
{

/// A recording of two places, `first_name` and `beta`, each with bytes of its
/// own.
fs::path write_two_places(const fs::path& folder,
                          const std::string& first_name = "alpha")
{
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    for (const std::string& name : {first_name, std::string("beta")})
    {
        vss::plugin::host::place_spec spec;
        spec.name = name;
        options.places.push_back(std::move(spec));
    }
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    const std::string from_alpha = "AAA";
    const std::string from_beta = "bb";
    REQUIRE(writer->add_data(0, 0, vss::data_direction::rx,
                             vss::byte_buffer(from_alpha.begin(),
                                              from_alpha.end())));
    REQUIRE(writer->add_data(1, 1'000, vss::data_direction::rx,
                             vss::byte_buffer(from_beta.begin(),
                                              from_beta.end())));
    REQUIRE(writer->finish().has_value());
    return folder;
}

} // namespace

TEST_CASE("timeline.load plays the place that source_place names")
{
    rig r;
    write_two_places(r.data / "recordings" / "two");
    r.have(rig::replay_instance());
    // The port is named like neither place, so the plugin says which to play.
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/two", std::string(port_name),
                                     1.0, instance_number, 1, false,
                                     "beta"))));
    REQUIRE(r.arrived(2));
    REQUIRE_EQ(r.first.written(), std::string("bb"));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE_EQ(r.handler->counts().bytes, std::uint64_t{2});
}

TEST_CASE("source_place wins over a place that is named like the port")
{
    rig r;
    write_two_places(r.data / "recordings" / "two", std::string(port_name));
    r.have(rig::replay_instance());
    // The first place is named like this port, and `beta` is asked for.
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/two", std::string(port_name),
                                     1.0, instance_number, 1, false,
                                     "beta"))));
    REQUIRE(r.arrived(2));
    REQUIRE_EQ(r.first.written(), std::string("bb"));
}

TEST_CASE("timeline.load refuses a source_place that the recording lacks")
{
    rig r;
    write_two_places(r.data / "recordings" / "two");
    r.have(rig::replay_instance());
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/two", std::string(port_name), 1.0,
                      instance_number, 1, false, "gamma")),
        api_errc::refused));
    REQUIRE_EQ(r.handler->counts().started, std::uint64_t{0});
    // Without it, two places and none named like the port is refused too.
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/two", std::string(port_name), 1.0)),
        api_errc::refused));
    // And a recording of one place is refused for a name it does not have,
    // though it would be played without a source_place.
    write_recording(r.data / "recordings" / "single", "only", {0}, {"a"});
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/single", std::string(port_name), 1.0,
                      instance_number, 1, false, "other")),
        api_errc::refused));
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/single",
                                     std::string(port_name), 1.0))));
}

// -- an instance of a fixture ---------------------------------------------------

TEST_CASE("a fixture plays through its own write, to the far end of a link")
{
    rig r;
    REQUIRE(r.hub->connect(r.first.endpoint->id(), r.distant.endpoint->id()));
    write_recording(r.data / "recordings" / "one", std::string(port_name),
                    {0, 1'000'000, 2'000'000}, {"abc", "de", "f"});
    r.have(rig::fixture_instance());
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/one", std::string(port_name),
                                     1.0, fixture_number))));
    // The bytes come out of the far end of the link: they arrived at the
    // fixture's port as the device sent them.
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.distant.written().size() >= 6;
        },
        20000ms));
    REQUIRE_EQ(r.distant.written(), std::string("abcdef"));
    // And they were not written to the device end of the mock, which is what
    // `endpoint::write` does and which only records them.
    REQUIRE_EQ(r.first.written(), std::string());
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    {
        std::lock_guard lock(r.fixture_mutex);
        REQUIRE_EQ(r.fixture_writes, std::string("abcdef"));
    }
    REQUIRE_EQ(r.handler->counts().chunks, std::uint64_t{3});
    REQUIRE_EQ(r.handler->counts().bytes, std::uint64_t{6});
    REQUIRE_EQ(r.handler->counts().write_errors, std::uint64_t{0});
}

TEST_CASE("a fixture plays at its own port only, and never the sent bytes")
{
    rig r;
    write_recording(r.data / "recordings" / "one", std::string(port_name), {0},
                    {"a"});
    r.have(rig::fixture_instance());
    // Another port than the one the owner made for the fixture.
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/one", std::string(loop_name), 1.0,
                      fixture_number)),
        api_errc::refused));
    // The program's bytes are not the device's to play.
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/one", std::string(port_name), 1.0,
                      fixture_number, 1, true)),
        api_errc::refused));
    REQUIRE_EQ(r.handler->counts().started, std::uint64_t{0});
    {
        std::lock_guard lock(r.fixture_mutex);
        REQUIRE(r.fixture_writes.empty());
    }
}

TEST_CASE("a fixture plays a break through the fixture's own break")
{
    rig r;
    write_break_recording(r.data / "recordings" / "dmx",
                          std::string(port_name), 20'000'000, true,
                          vss::data_direction::rx);
    r.have(rig::fixture_instance());
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/dmx", std::string(port_name),
                                     1.0, fixture_number))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    {
        std::lock_guard lock(r.fixture_mutex);
        REQUIRE_EQ(r.fixture_writes, std::string("ABCD"));
        REQUIRE_EQ(r.fixture_breaks.size(), std::size_t{1});
        REQUIRE_EQ(r.fixture_breaks.front(), std::uint64_t{20'000});
    }
    REQUIRE_EQ(r.handler->counts().breaks, std::uint64_t{1});
    REQUIRE_EQ(r.handler->counts().breaks_not_played, std::uint64_t{0});
}

TEST_CASE("a fixture skips the control lines of the recording")
{
    rig r;
    const fs::path folder = r.data / "recordings" / "lines";
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::string(port_name);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    const std::string text = "x";
    REQUIRE(writer->add_data(0, 0, vss::data_direction::rx,
                             vss::byte_buffer(text.begin(), text.end())));
    vss::control_lines lines;
    lines.set(vss::control_line::cts, true);
    vss::control_lines changed;
    changed.set(vss::control_line::cts, true);
    REQUIRE(writer->add_line(0, 1'000, lines, changed));
    REQUIRE(writer->finish().has_value());
    r.have(rig::fixture_instance());
    REQUIRE(rig::is_ok(r.ask(load_of("recordings/lines",
                                     std::string(port_name), 1.0,
                                     fixture_number))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    REQUIRE_EQ(r.handler->counts().lines_skipped, std::uint64_t{1});
    REQUIRE_EQ(r.handler->counts().line_changes, std::uint64_t{0});
}

// -- timeline.done -----------------------------------------------------------

TEST_CASE("timeline.done is sent once when a replay plays its last chunk")
{
    rig r;
    write_recording(r.data / "recordings" / "one", std::string(port_name),
                    {0, 1'000'000, 2'000'000}, {"abc", "de", "f"});
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/one", std::string(port_name), 1.0))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    r.settle();
    const auto sent = r.dones();
    REQUIRE_EQ(sent.size(), std::size_t{1});
    REQUIRE_EQ(sent[0].instance, instance_number);
    REQUIRE(sent[0].outcome == timeline_outcome::finished);
    // The notification is the only one, and the answer came before it.
    REQUIRE_EQ(r.notified.size(), std::size_t{1});

    // A second replay of the same instance is a second notification.
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/one", std::string(port_name), 1.0, 3, 2))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 2;
        },
        20000ms));
    r.settle();
    REQUIRE_EQ(r.dones().size(), std::size_t{2});
}

TEST_CASE("timeline.done is sent for a recording with no chunk to play")
{
    rig r;
    write_recording(r.data / "recordings" / "none", std::string(port_name), {},
                    {});
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/none", std::string(port_name), 1.0))));
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    r.settle();
    const auto sent = r.dones();
    REQUIRE_EQ(sent.size(), std::size_t{1});
    REQUIRE(sent[0].outcome == timeline_outcome::finished);
}

TEST_CASE("timeline.done says failed when the recording cannot be read on")
{
    rig r;
    const fs::path folder = r.data / "recordings" / "changes";
    recording_options options;
    options.origin_utc = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    vss::plugin::host::place_spec spec;
    spec.name = std::string(port_name);
    options.places.push_back(std::move(spec));
    options.made_by.plugin = "com.example.replay";
    options.made_by.version = "1.0.0";
    auto writer = recording_writer::open(folder, std::move(options));
    REQUIRE(writer.has_value());
    // More than the first read takes (1 MiB), all of it 1 s into the replay,
    // so that the next read does not begin before the file is changed.
    constexpr std::size_t chunks = 1200;
    for (std::size_t i = 0; i < chunks; ++i)
    {
        const std::string chunk(1000, 'x');
        const vss::byte_buffer bytes(chunk.begin(), chunk.end());
        REQUIRE(writer->add_data(0, 1'000'000'000 + i, vss::data_direction::rx,
                                 bytes));
    }
    REQUIRE(writer->finish().has_value());
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/changes", std::string(port_name), 1.0))));
    // The file is changed after the host checked it whole.
    std::size_t changed = 0;
    for (const auto& entry : fs::directory_iterator(folder))
    {
        if (entry.path().filename() == vss::plugin::host::recording_index_name)
            continue;
        std::ofstream more(entry.path(), std::ios::binary | std::ios::app);
        REQUIRE(more.good());
        more << "this is not a line of a recording\n";
        ++changed;
    }
    REQUIRE_EQ(changed, std::size_t{1});
    REQUIRE(wait_until(
        [&]
        {
            r.pump();
            return r.handler->counts().finished == 1;
        },
        20000ms));
    r.settle();
    REQUIRE_EQ(r.handler->counts().read_errors, std::uint64_t{1});
    REQUIRE_EQ(r.handler->playing(), std::size_t{0});
    const auto sent = r.dones();
    REQUIRE_EQ(sent.size(), std::size_t{1});
    REQUIRE_EQ(sent[0].instance, instance_number);
    REQUIRE(sent[0].outcome == timeline_outcome::failed);
}

TEST_CASE("timeline.done is not sent for a replay that is stopped")
{
    rig r;
    write_recording(r.data / "recordings" / "long", std::string(port_name),
                    {0, 200'000'000}, {"a", "b"});
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/long", std::string(port_name), 1.0))));
    REQUIRE_EQ(r.handler->playing(), std::size_t{1});
    // The user removes the instance.
    r.instances->want({});
    r.handler->instances_changed();
    REQUIRE_EQ(r.handler->playing(), std::size_t{0});
    // The time of the last chunk passes.
    const auto end = std::chrono::steady_clock::now() + 400ms;
    while (std::chrono::steady_clock::now() < end)
    {
        r.pump();
        std::this_thread::sleep_for(5ms);
    }
    REQUIRE_EQ(r.handler->counts().finished, std::uint64_t{0});
    REQUIRE(r.dones().empty());
}

TEST_CASE("timeline.done is not sent when the plugin goes away")
{
    rig r;
    write_recording(r.data / "recordings" / "long", std::string(port_name),
                    {0, 200'000'000}, {"a", "b"});
    r.have(rig::replay_instance());
    REQUIRE(rig::is_ok(
        r.ask(load_of("recordings/long", std::string(port_name), 1.0))));
    r.handler->plugin_gone();
    REQUIRE_EQ(r.handler->playing(), std::size_t{0});
    const auto end = std::chrono::steady_clock::now() + 400ms;
    while (std::chrono::steady_clock::now() < end)
    {
        r.pump();
        std::this_thread::sleep_for(5ms);
    }
    REQUIRE_EQ(r.handler->counts().finished, std::uint64_t{0});
    REQUIRE(r.dones().empty());
}

TEST_CASE("timeline.done is not sent for a request that was refused")
{
    rig r;
    r.have(rig::replay_instance());
    REQUIRE(rig::is_error(
        r.ask(load_of("recordings/none", std::string(port_name), 1.0)),
        api_errc::refused));
    r.settle();
    REQUIRE(r.dones().empty());
}
