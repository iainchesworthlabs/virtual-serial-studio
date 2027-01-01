//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// Device sessions (`device_hub`) and chosen files (`make_file_point`) on their
// own.  A test plays the plugin: it offers messages and reads what comes back.
// The device is a fake that answers each write, so no port is needed.

#include <vss/plugin/host/device_point.hpp>
#include <vss/plugin/host/file_point.hpp>
#include <vss/plugin/host/panel_point.hpp>

#include "test_framework.hpp"

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using namespace vss;
using namespace vss::plugin;
using namespace vss::plugin::host;
using namespace std::chrono_literals;

namespace
{

namespace fs = std::filesystem;

/// What happened to the devices, in order, as short words.
struct diary
{
    void add(const std::string& what)
    {
        const std::scoped_lock lock(mutex);
        lines.push_back(what);
    }

    std::vector<std::string> all()
    {
        const std::scoped_lock lock(mutex);
        return lines;
    }

    bool has(const std::string& what)
    {
        const std::scoped_lock lock(mutex);
        return std::ranges::find(lines, what) != lines.end();
    }

    std::mutex mutex;
    std::vector<std::string> lines;
};

/// A device that sends back what it is sent.
class echo_device final : public transport
{
public:
    echo_device(executor_type executor, std::shared_ptr<diary> log,
                unsigned baud)
        : executor_(std::move(executor)), log_(std::move(log))
    {
        format_.baud_rate = baud;
    }

    std::string describe() const override { return "echo"; }

    bool is_open() const override
    {
        const std::scoped_lock lock(mutex_);
        return open_;
    }

    void async_read_some(boost::asio::mutable_buffer buffer,
                         io_handler handler) override
    {
        const std::scoped_lock lock(mutex_);
        into_ = buffer;
        reader_ = std::move(handler);
        settle();
    }

    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override
    {
        const std::scoped_lock lock(mutex_);
        const auto* const first = static_cast<const char*>(buffer.data());
        if (stuck_)
            return;
        // Half at a time, so that the rest has to be written too.
        const std::size_t size = (buffer.size() + 1) / 2;
        waiting_.insert(waiting_.end(), first, first + size);
        boost::asio::post(executor_, [handler = std::move(handler), size]
                          { handler({}, size); });
        settle();
    }

    void close() override
    {
        log_->add("close");
        stop(boost::asio::error::operation_aborted);
    }

    /// The device is pulled out.
    void unplug() { stop(boost::asio::error::eof); }

    void line_error()
    {
        const std::scoped_lock lock(mutex_);
        finish(boost::asio::error::no_buffer_space, 0);
    }

    bool is_line_error(boost::system::error_code ec) const noexcept override
    {
        return ec == boost::asio::error::no_buffer_space;
    }

    void send(const std::string& text)
    {
        const std::scoped_lock lock(mutex_);
        waiting_.insert(waiting_.end(), text.begin(), text.end());
        settle();
    }

    void set_control_line(control_line line, bool state) override
    {
        log_->add(std::string(line == control_line::dtr ? "dtr" : "rts") +
                  (state ? "+" : "-"));
    }

    std::optional<line_format> peer_format() const override
    {
        const std::scoped_lock lock(mutex_);
        return format_;
    }

    void apply_peer_format(const line_format& format) override
    {
        if (format.baud_rate == 12345)
            return; // a speed this device does not have
        log_->add("baud " + std::to_string(format.baud_rate));
        const std::scoped_lock lock(mutex_);
        format_ = format;
    }

private:
    void stop(boost::system::error_code ec)
    {
        const std::scoped_lock lock(mutex_);
        open_ = false;
        finish(ec, 0);
    }

    void finish(boost::system::error_code ec, std::size_t size)
    {
        if (auto handler = std::exchange(reader_, nullptr))
            boost::asio::post(executor_, [handler = std::move(handler), ec,
                                          size] { handler(ec, size); });
    }

    void settle()
    {
        if (!reader_ || waiting_.empty())
            return;
        const std::size_t size = std::min(waiting_.size(), into_.size());
        std::copy_n(waiting_.begin(), size, static_cast<char*>(into_.data()));
        waiting_.erase(waiting_.begin(),
                       waiting_.begin() + static_cast<std::ptrdiff_t>(size));
        finish({}, size);
    }

    const executor_type executor_;
    const std::shared_ptr<diary> log_;
    mutable std::mutex mutex_;
    bool open_ = true;
    bool stuck_ = false;
    line_format format_;
    boost::asio::mutable_buffer into_;
    io_handler reader_;
    std::deque<char> waiting_;
};

/// The service's strand, and the messages that the plugin gets.
struct stage
{
    stage() : runner([this] { io.run(); }) {}

    ~stage()
    {
        guard.reset();
        runner.join();
    }

    stage(const stage&) = delete;
    stage& operator=(const stage&) = delete;

    extension_context context(std::vector<permission> granted)
    {
        extension_context out;
        out.plugin_id = "com.example.boards";
        out.granted = std::move(granted);
        out.executor = io.get_executor();
        out.link.answer = [this](std::uint64_t re, api_message message)
        {
            message.re = re;
            keep(std::move(message));
        };
        out.link.notify = [this](api_message message)
        { keep(std::move(message)); };
        return out;
    }

    void keep(api_message message)
    {
        const std::scoped_lock lock(mutex);
        got.push_back(std::move(message));
        changed.notify_all();
    }

    /// Runs `work` on the strand and waits for it.
    void on_strand(const std::function<void()>& work)
    {
        std::promise<void> done;
        boost::asio::post(io,
                          [&]
                          {
                              work();
                              done.set_value();
                          });
        done.get_future().wait();
    }

    /// Takes the first message that `wanted` accepts.
    api_message wait_for(const std::function<bool(const api_message&)>& wanted,
                         const std::string& what)
    {
        std::unique_lock lock(mutex);
        std::optional<api_message> out;
        const auto look = [&]
        {
            const auto found = std::ranges::find_if(got, wanted);
            if (found == got.end())
                return false;
            out = std::move(*found);
            got.erase(found);
            return true;
        };
        if (!changed.wait_for(lock, 10s, look) || !out)
            throw vss_test::failure("no " + what + " came");
        return *std::move(out);
    }

    api_message answer_to(std::uint64_t id)
    {
        return wait_for([id](const api_message& each) { return each.re == id; },
                        "answer to " + std::to_string(id));
    }

    boost::asio::io_context io{1};
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type>
        guard{io.get_executor()};
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<api_message> got;
    std::thread runner;
};

/// A handler, and the messages that go to it.
struct plugin_side
{
    explicit plugin_side(stage& on) : where(on) {}

    ~plugin_side()
    {
        try
        {
            where.on_strand([this] { handler.reset(); });
        }
        catch (...)
        {
            // best effort: nobody is left to tell.
        }
    }

    plugin_side(const plugin_side&) = delete;
    plugin_side& operator=(const plugin_side&) = delete;

    template <class M> std::uint64_t ask(const M& body)
    {
        const std::uint64_t id =
            M::role() == api_role::request ? next++ : std::uint64_t{0};
        auto message = encode_as(body, id);
        REQUIRE(message.has_value());
        where.on_strand([&] { REQUIRE(handler->take(*message)); });
        return id;
    }

    /// `ok`, or the name of the error.
    template <class M> std::string result_of(const M& body)
    {
        const api_message answer = where.answer_to(ask(body));
        if (const auto* const error = std::get_if<error_message>(&answer.body))
            return error->value;
        return answer.op;
    }

    template <class A, class M> A answer(const M& body)
    {
        const api_message message = where.answer_to(ask(body));
        if (const auto* const error = std::get_if<error_message>(&message.body))
            throw vss_test::failure(error->value + ": " + error->message);
        auto out = decode_as<A>(message);
        REQUIRE(out.has_value());
        return std::move(*out);
    }

    stage& where;
    std::unique_ptr<extension_handler> handler;
    std::uint64_t next = 1;
};

/// A computer with two devices, of which a port uses the second.
struct computer
{
    explicit computer(std::vector<permission> granted = {
                          permission::serial_devices,
                          permission::serial_session})
    {
        listed_device first;
        first.path = "COM5";
        first.identity = "usb-1";
        listed_device second;
        second.path = "COM6";
        second.identity = "usb-2";
        second.held_by = "Meter";
        devices = {first, second};

        device_owner owner;
        owner.list = [this]
        {
            const std::scoped_lock lock(mutex);
            return devices;
        };
        owner.open =
            [this](const transport::executor_type& executor,
                   const std::string& path,
                   std::uint32_t baud) -> result<std::shared_ptr<transport>>
        {
            log->add("open " + path);
            auto made = std::make_shared<echo_device>(executor, log, baud);
            const std::scoped_lock lock(mutex);
            last = made;
            return std::shared_ptr<transport>(made);
        };
        owner.stop_port = [this](const std::string& port) -> result<void>
        {
            log->add("stop " + port);
            return {};
        };
        owner.start_port = [this](const std::string& port)
        { log->add("start " + port); };
        hub = device_hub::create(std::move(owner));
        side.handler = hub->make_point(where.context(std::move(granted)));
    }

    std::shared_ptr<echo_device> device()
    {
        const std::scoped_lock lock(mutex);
        return last;
    }

    device_opened_message open(const std::string& path, bool take_over = false)
    {
        device_open_message body;
        body.path = path;
        body.take_over = take_over;
        return side.answer<device_opened_message>(body);
    }

    /// The next bytes of a session, `size` of them in all.
    std::string bytes(std::size_t size)
    {
        std::string out;
        while (out.size() < size)
        {
            const auto data = decode_as<device_data_message>(
                where.wait_for([](const api_message& each)
                               { return each.op == "device.data"; }, "data"));
            REQUIRE(data.has_value());
            out.append(data->data.begin(), data->data.end());
        }
        return out;
    }

    device_closed_message closed()
    {
        const auto out = decode_as<device_closed_message>(where.wait_for(
            [](const api_message& each) { return each.op == "device.closed"; },
            "device.closed"));
        REQUIRE(out.has_value());
        return *out;
    }

    std::mutex mutex;
    std::vector<listed_device> devices;
    std::shared_ptr<echo_device> last;
    std::shared_ptr<diary> log = std::make_shared<diary>();
    stage where;
    std::shared_ptr<device_hub> hub;
    plugin_side side{where};
};

device_write_message writing(std::uint64_t session, const std::string& text)
{
    device_write_message body;
    body.session = session;
    body.data.assign(text.begin(), text.end());
    return body;
}

} // namespace

TEST_CASE("plugin device: a session carries bytes, speed and lines")
{
    computer pc;
    REQUIRE_EQ(pc.side.answer<device_list_result_message>(device_list_message{})
                   .devices.size(),
               std::size_t{2});
    const auto opened = pc.open("COM5");
    REQUIRE_EQ(opened.path, std::string("COM5"));
    REQUIRE_EQ(opened.identity, std::string("usb-1"));
    REQUIRE(opened.took_over.empty());

    REQUIRE_EQ(pc.side.result_of(writing(opened.session, "hello board")),
               std::string("ok"));
    REQUIRE_EQ(pc.bytes(11), std::string("hello board"));

    device_set_message set;
    set.session = opened.session;
    set.baud = 921600;
    set.dtr = true;
    REQUIRE_EQ(pc.side.result_of(set), std::string("ok"));
    REQUIRE(pc.log->has("baud 921600"));
    REQUIRE(pc.log->has("dtr+"));
    set.baud = 12345;
    REQUIRE_EQ(pc.side.result_of(set), std::string("refused"));

    REQUIRE_EQ(
        pc.side.result_of(device_close_message{.session = opened.session}),
        std::string("ok"));
    // RTS goes off before DTR, so an ESP32 is not restarted.
    const auto log = pc.log->all();
    REQUIRE(log.size() >= 3);
    REQUIRE(std::vector<std::string>(log.end() - 3, log.end()) ==
            std::vector<std::string>({"rts-", "dtr-", "close"}));
    REQUIRE_EQ(pc.side.result_of(writing(opened.session, "x")),
               std::string("refused"));
    // The device is free again.
    (void)pc.open("COM5");
}

TEST_CASE("plugin device: what a plugin may not open is refused")
{
    {
        computer pc({permission::serial_devices});
        device_open_message body;
        body.path = "COM5";
        REQUIRE_EQ(pc.side.result_of(body), std::string("not_granted"));
    }
    computer pc({permission::serial_session});
    REQUIRE_EQ(pc.side.result_of(device_list_message{}),
               std::string("not_granted"));
    device_open_message body;
    body.path = "/etc/passwd";
    REQUIRE_EQ(pc.side.result_of(body), std::string("refused"));
    body.path = "COM5";
    body.identity = "usb-9";
    REQUIRE_EQ(pc.side.result_of(body), std::string("refused"));
    body.identity.clear();
    REQUIRE_EQ(pc.side.result_of(body), std::string("device.opened"));
    REQUIRE_EQ(pc.side.result_of(body), std::string("busy"));
    // A port uses this one, and the plugin did not ask to stop it.
    body.path = "COM6";
    REQUIRE_EQ(pc.side.result_of(body), std::string("refused"));
    REQUIRE(!pc.log->has("stop Meter"));
}

TEST_CASE("plugin device: a port that was stopped for a session starts again")
{
    computer pc;
    REQUIRE_EQ(pc.open("COM6", true).took_over, std::string("Meter"));
    REQUIRE(pc.log->has("stop Meter"));
    REQUIRE(!pc.log->has("start Meter"));
    // The plugin dies without a word.
    pc.where.on_strand([&] { pc.side.handler->plugin_gone(); });
    for (int i = 0; i < 500 && !pc.log->has("start Meter"); ++i)
        std::this_thread::sleep_for(10ms);
    const auto log = pc.log->all();
    REQUIRE(log.size() >= 2);
    REQUIRE_EQ(log[log.size() - 2], std::string("close"));
    REQUIRE_EQ(log.back(), std::string("start Meter"));
}

TEST_CASE("plugin device: destroying the hub ends the sessions first")
{
    computer pc;
    (void)pc.open("COM6", true);
    pc.hub.reset();
    REQUIRE(pc.log->has("start Meter"));
    REQUIRE(pc.closed().code == device_closed_code::host_stopped);
}

TEST_CASE("plugin device: steps keep their order and time, and bytes go on")
{
    computer pc;
    const auto session = pc.open("COM5").session;
    device_steps_message steps;
    steps.session = session;
    steps.steps = {
        device_step{.dtr = false, .rts = true, .baud = {}, .wait_ms = 150},
        device_step{.dtr = true, .rts = false, .baud = {}, .wait_ms = 50},
        device_step{.dtr = false, .rts = {}, .baud = 74880, .wait_ms = 0}};
    const auto before = std::chrono::steady_clock::now();
    const std::uint64_t id = pc.side.ask(steps);
    REQUIRE_EQ(pc.side.result_of(steps), std::string("busy"));
    REQUIRE_EQ(pc.side.result_of(writing(session, "sync")), std::string("ok"));
    REQUIRE_EQ(pc.bytes(4), std::string("sync"));
    REQUIRE(!pc.log->has("dtr+"));
    REQUIRE_EQ(pc.where.answer_to(id).op, std::string("ok"));
    REQUIRE(std::chrono::steady_clock::now() - before >= 200ms);
    const std::vector<std::string> wanted{
        "open COM5", "dtr-", "rts+", "dtr+", "rts-", "baud 74880", "dtr-"};
    REQUIRE(pc.log->all() == wanted);
}

TEST_CASE("plugin device: a device that restarts is opened again")
{
    computer pc;
    const auto session = pc.open("COM5").session;
    {
        const std::scoped_lock lock(pc.mutex);
        pc.devices.front().path = "COM12";
    }
    pc.device()->unplug();
    // Another device took the old name: it is not this board.
    {
        const std::scoped_lock lock(pc.mutex);
        listed_device other;
        other.path = "COM5";
        other.identity = "usb-7";
        pc.devices.push_back(other);
    }
    device_reopen_message again;
    again.session = session;
    again.timeout_ms = 5000;
    const auto opened = pc.side.answer<device_opened_message>(again);
    REQUIRE_EQ(opened.session, session);
    REQUIRE_EQ(opened.path, std::string("COM12"));
    REQUIRE_EQ(pc.side.result_of(writing(session, "back")), std::string("ok"));
    REQUIRE_EQ(pc.bytes(4), std::string("back"));
    // The old name is free, the new one is not.
    REQUIRE_EQ(pc.open("COM5").identity, std::string("usb-7"));
}

TEST_CASE("plugin device: a device that does not come back ends the session")
{
    computer pc;
    const auto session = pc.open("COM6", true).session;
    {
        const std::scoped_lock lock(pc.mutex);
        pc.devices.clear();
    }
    device_reopen_message again;
    again.session = session;
    again.timeout_ms = 400;
    REQUIRE_EQ(pc.side.result_of(again), std::string("timeout"));
    REQUIRE(pc.log->has("start Meter"));
    REQUIRE_EQ(pc.side.result_of(again), std::string("refused"));
}

TEST_CASE("plugin device: a device that is pulled out is reported")
{
    computer pc;
    const auto session = pc.open("COM5").session;
    {
        const std::scoped_lock lock(pc.mutex);
        pc.devices.clear();
    }
    pc.device()->unplug();
    const auto closed = pc.closed();
    REQUIRE_EQ(closed.session, session);
    REQUIRE(closed.code == device_closed_code::unplugged);
}

TEST_CASE("plugin device: the person can take a device back")
{
    computer pc;
    (void)pc.open("COM6", true);
    REQUIRE(!pc.hub->take_back("COM5"));
    REQUIRE(pc.hub->take_back("COM6"));
    REQUIRE(pc.closed().code == device_closed_code::taken_back);
    REQUIRE(pc.log->has("start Meter"));
}

TEST_CASE("plugin device: a line error is told and the session goes on")
{
    computer pc;
    const auto session = pc.open("COM5").session;
    // The first read is armed when its echo arrives.
    REQUIRE_EQ(pc.side.result_of(writing(session, "a")), std::string("ok"));
    REQUIRE_EQ(pc.bytes(1), std::string("a"));
    std::this_thread::sleep_for(50ms);
    pc.device()->line_error();
    const auto data = decode_as<device_data_message>(
        pc.where.wait_for([](const api_message& each)
                          { return each.op == "device.data"; }, "line error"));
    REQUIRE(data.has_value());
    REQUIRE(data->line_error);
    REQUIRE_EQ(pc.side.result_of(writing(session, "b")), std::string("ok"));
    REQUIRE_EQ(pc.bytes(1), std::string("b"));
}

TEST_CASE("plugin device: the host reads no further than the window")
{
    computer pc;
    const auto session = pc.open("COM5").session;
    const std::size_t whole = device_window + 100000;
    pc.device()->send(std::string(whole, 'x'));
    const std::string first = pc.bytes(device_window);
    std::this_thread::sleep_for(100ms);
    REQUIRE(first.size() < whole);
    {
        const std::scoped_lock lock(pc.where.mutex);
        REQUIRE(pc.where.got.empty());
    }
    device_ack_message ack;
    ack.session = session;
    ack.bytes = static_cast<std::uint32_t>(device_window);
    (void)pc.side.ask(ack);
    REQUIRE_EQ(first.size() + pc.bytes(whole - first.size()).size(), whole);
}

// -- chosen files -------------------------------------------------------------

namespace
{

struct folder
{
    folder()
        : path(fs::temp_directory_path() /
               ("vss-files-" + std::to_string(std::chrono::steady_clock::now()
                                                  .time_since_epoch()
                                                  .count())))
    {
        fs::create_directories(path);
    }

    ~folder()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }

    folder(const folder&) = delete;
    folder& operator=(const folder&) = delete;

    std::string file(const std::string& name) const
    {
        const auto text = (path / name).u8string();
        return {text.begin(), text.end()};
    }

    void put(const std::string& name, const std::string& text) const
    {
        std::ofstream(path / name, std::ios::binary) << text;
    }

    std::string get(const std::string& name) const
    {
        std::ifstream in(path / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>()};
    }

    fs::path path;
};

file_open_message opening(const std::string& path, file_access access,
                          const std::string& name = {})
{
    file_open_message body;
    body.path = path;
    body.access = access;
    body.name = name;
    return body;
}

} // namespace

TEST_CASE("plugin files: only what the user picked can be read and written")
{
    const folder dir;
    dir.put("app.bin", "firmware");
    stage where;
    plugin_side side{where};
    const auto chosen = std::make_shared<chosen_paths>();
    side.handler = make_file_point(
        where.context({permission::fs_read, permission::fs_write}), chosen,
        where.io.get_executor());

    const std::string path = dir.file("app.bin");
    REQUIRE_EQ(side.result_of(opening(path, file_access::read)),
               std::string("refused"));
    where.on_strand([&] { chosen->add(path, file_access::read, false); });
    // Picked to read is not picked to write.
    REQUIRE_EQ(side.result_of(opening(path, file_access::write)),
               std::string("refused"));
    const auto opened =
        side.answer<file_opened_message>(opening(path, file_access::read));
    REQUIRE_EQ(opened.size, std::uint64_t{8});
    const auto part = side.answer<file_data_message>(
        file_read_message{.file = opened.file, .offset = 4, .size = 100});
    REQUIRE_EQ(std::string(part.data.begin(), part.data.end()),
               std::string("ware"));
    REQUIRE(
        side.answer<file_data_message>(
                file_read_message{.file = opened.file, .offset = 8, .size = 1})
            .data.empty());
    REQUIRE_EQ(
        side.result_of(file_write_message{.file = opened.file, .data = {1}}),
        std::string("refused"));
    REQUIRE_EQ(side.result_of(file_close_message{.file = opened.file}),
               std::string("ok"));
    REQUIRE_EQ(side.result_of(file_close_message{.file = opened.file}),
               std::string("refused"));
}

TEST_CASE("plugin files: a written file is there only once it is whole")
{
    const folder dir;
    dir.put("backup.bin", "old");
    stage where;
    plugin_side side{where};
    const auto chosen = std::make_shared<chosen_paths>();
    const std::string home = dir.file("");
    chosen->add(home, file_access::write, true);
    side.handler = make_file_point(where.context({permission::fs_write}),
                                   chosen, where.io.get_executor());

    const auto wanted = opening(home, file_access::write, "backup.bin");
    auto file = side.answer<file_opened_message>(wanted).file;
    REQUIRE_EQ(side.result_of(wanted), std::string("busy"));
    const file_write_message more{.file = file, .data = {'n', 'e', 'w'}};
    REQUIRE_EQ(side.result_of(more), std::string("ok"));
    REQUIRE_EQ(dir.get("backup.bin"), std::string("old"));
    REQUIRE_EQ(
        side.result_of(file_close_message{.file = file, .commit = false}),
        std::string("ok"));
    REQUIRE_EQ(dir.get("backup.bin"), std::string("old"));
    REQUIRE(!fs::exists(dir.path / "backup.bin.vss-part"));

    file = side.answer<file_opened_message>(wanted).file;
    REQUIRE_EQ(side.result_of(file_write_message{.file = file, .data = {'n'}}),
               std::string("ok"));
    REQUIRE_EQ(side.result_of(file_write_message{.file = file, .data = {'w'}}),
               std::string("ok"));
    REQUIRE_EQ(side.result_of(file_close_message{.file = file}),
               std::string("ok"));
    REQUIRE_EQ(dir.get("backup.bin"), std::string("nw"));

    // A plugin that dies in the middle leaves the file as it was.
    file = side.answer<file_opened_message>(wanted).file;
    REQUIRE_EQ(side.result_of(file_write_message{.file = file, .data = {'x'}}),
               std::string("ok"));
    where.on_strand([&] { side.handler->plugin_gone(); });
    where.on_strand([] {});
    where.on_strand([] {});
    REQUIRE_EQ(dir.get("backup.bin"), std::string("nw"));
    REQUIRE(!fs::exists(dir.path / "backup.bin.vss-part"));
    // What the user picked counts for the run that is over.
    REQUIRE_EQ(side.result_of(wanted), std::string("refused"));
}

TEST_CASE("plugin files: a path counts when the user gives it in a panel")
{
    stage where;
    auto context = where.context({});
    panel_spec panel;
    panel.id = "main";
    context.declared_panels = {panel};
    const auto chosen = std::make_shared<chosen_paths>();
    const auto hub = panel_hub::create();
    std::unique_ptr<panel_point> point;
    where.on_strand(
        [&]
        {
            point = hub->make_point(context, chosen);
            point->plugin_ready();
        });

    panel_view view;
    panel_control control;
    control.id = "app";
    control.label = "Program";
    control.type = panel_control_type::path;
    control.value = std::string("/shown/by/the/plugin");
    panel_action action;
    action.id = "save";
    action.label = "Back up";
    action.ask = panel_ask{.type = panel_ask_type::path,
                           .label = "Save as",
                           .value = "",
                           .kind = path_kind::file,
                           .access = path_access::write};
    view.controls = {control};
    view.actions = {action};
    panel_state_message state;
    state.panel = "main";
    state.view = to_json(view);
    const auto message = encode_as(state);
    REQUIRE(message.has_value());
    where.on_strand([&] { REQUIRE(point->take(*message)); });

    const auto give = [&](panel_event_kind kind, const std::string& item,
                          const std::string& path)
    {
        panel_event_message event;
        event.panel = "main";
        event.kind = kind;
        event.item = item;
        event.value = "\"" + path + "\"";
        REQUIRE(hub->send_event("com.example.boards", event));
    };
    give(panel_event_kind::change, "app", "/home/a/app.bin");
    give(panel_event_kind::action, "save", "/home/a/b.bin");
    give(panel_event_kind::change, "other", "/home/a/c.bin");
    where.on_strand(
        [&]
        {
            REQUIRE(chosen->has("/home/a/app.bin", file_access::read, false));
            REQUIRE(chosen->has("/home/a/b.bin", file_access::write, false));
            REQUIRE(!chosen->has("/home/a/b.bin", file_access::read, false));
            REQUIRE(!chosen->has("/home/a/c.bin", file_access::read, false));
            REQUIRE(
                !chosen->has("/shown/by/the/plugin", file_access::read, false));
            point.reset();
        });
}
