//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// The plugin in plugins/boards with the real device sessions and chosen files
// of the host, and a simulated chip where the serial device would be.  The
// test presses what a person presses in the panel, and reads what it shows.

#include <boards_plugin.hpp>
#include <simulated_chip.hpp>
#include <vss/plugin/host/device_point.hpp>
#include <vss/plugin/host/file_point.hpp>
#include <vss/plugin/host/panel_point.hpp>
#include <vss/plugin/host/service.hpp>

#include "test_framework.hpp"

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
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
#include <vector>

using namespace vss;
using namespace vss::plugin;
using namespace vss::plugin::host;
using namespace std::chrono_literals;
using board_flasher::simulated_chip;
using board_flasher::simulated_kind;

namespace
{

namespace fs = std::filesystem;

/// A chip, its lines and the time that passes, for a session at a time.
struct wired_chip
{
    wired_chip(simulated_kind kind, std::uint32_t size)
        : chip(simulated_chip::make(kind, size))
    {
    }
    std::mutex mutex;
    std::unique_ptr<simulated_chip> chip;
    bool dtr = false;
    bool rts = false;
    /// DTR and RTS are not connected to the chip.
    bool no_lines = false;
    /// This many times, the chip starts again after its first answer, and is
    /// then not heard until somebody starts it.
    int bounces = 0;
    /// No chip: TX and RX of the adapter are joined.
    bool joined = false;
};

/// The serial device that the chip is on.
// NOLINTNEXTLINE(misc-multiple-inheritance): shared_from_this is a mixin.
class chip_transport final : public transport,
                             public std::enable_shared_from_this<chip_transport>
{
public:
    chip_transport(const executor_type& executor,
                   std::shared_ptr<wired_chip> on, std::uint32_t baud)
        : executor_(executor), timer_(executor), on_(std::move(on))
    {
        format_.baud_rate = baud;
        const std::scoped_lock lock(on_->mutex);
        on_->chip->set_speed(baud);
        if (on_->chip->usb_inside)
        {
            on_->chip->open_lines();
            on_->dtr = true;
            on_->rts = true;
        }
    }

    std::string describe() const override { return "chip"; }
    bool is_open() const override { return open_; }

    void async_read_some(boost::asio::mutable_buffer buffer,
                         io_handler handler) override
    {
        into_ = buffer;
        reader_ = std::move(handler);
        look();
    }

    void async_write_some(boost::asio::const_buffer buffer,
                          io_handler handler) override
    {
        {
            const std::scoped_lock lock(on_->mutex);
            const auto* const data =
                static_cast<const std::uint8_t*>(buffer.data());
            if (on_->joined)
                waiting_.insert(waiting_.end(), data, data + buffer.size());
            else
                on_->chip->receive(data, buffer.size());
        }
        boost::asio::post(executor_,
                          [handler = std::move(handler), size = buffer.size()]
                          { handler({}, size); });
        look();
    }

    void close() override
    {
        open_ = false;
        timer_.cancel();
        if (auto handler = std::exchange(reader_, nullptr))
            boost::asio::post(
                executor_, [handler = std::move(handler)]
                { handler(boost::asio::error::operation_aborted, 0); });
    }

    void set_control_line(control_line line, bool state) override
    {
        const std::scoped_lock lock(on_->mutex);
        if (on_->no_lines)
            return;
        (line == control_line::dtr ? on_->dtr : on_->rts) = state;
        on_->chip->set_lines(on_->dtr, on_->rts);
    }

    std::optional<line_format> peer_format() const override { return format_; }

    void apply_peer_format(const line_format& format) override
    {
        format_ = format;
        const std::scoped_lock lock(on_->mutex);
        on_->chip->set_speed(format.baud_rate);
    }

private:
    void look()
    {
        if (!reader_)
            return;
        if (waiting_.empty())
        {
            const std::scoped_lock lock(on_->mutex);
            waiting_ = on_->chip->take_output();
            if (!waiting_.empty() && on_->bounces > 0)
            {
                --on_->bounces;
                on_->chip->faults.silent = true;
            }
        }
        if (waiting_.empty())
        {
            timer_.expires_after(1ms);
            timer_.async_wait(
                [self = shared_from_this()](boost::system::error_code ec)
                {
                    if (!ec)
                        self->look();
                });
            return;
        }
        const std::size_t size = std::min(waiting_.size(), into_.size());
        std::copy_n(waiting_.begin(), size,
                    static_cast<std::uint8_t*>(into_.data()));
        waiting_.erase(waiting_.begin(),
                       waiting_.begin() + static_cast<std::ptrdiff_t>(size));
        boost::asio::post(executor_, [handler = std::exchange(reader_, nullptr),
                                      size] { handler({}, size); });
    }

    executor_type executor_;
    boost::asio::steady_timer timer_;
    std::shared_ptr<wired_chip> on_;
    bool open_ = true;
    line_format format_;
    boost::asio::mutable_buffer into_;
    io_handler reader_;
    std::vector<std::uint8_t> waiting_;
};

/// A folder that goes away with the test.
struct scratch_folder
{
    scratch_folder()
        : path(fs::temp_directory_path() /
               ("vss-boards-" +
                std::to_string(std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count())))
    {
        fs::create_directories(path);
    }
    ~scratch_folder()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    scratch_folder(const scratch_folder&) = delete;
    scratch_folder& operator=(const scratch_folder&) = delete;
    fs::path path;
};

/// Studio, as much of it as the plugin sees, and the person at it.
class bench
{
public:
    bench(simulated_kind kind, std::uint32_t size, const fs::path& folder)
        : chip(std::make_shared<wired_chip>(kind, size)), folder_(folder)
    {
        listed_device device;
        device.path = "COM5";
        device.identity = "usb-1";
        device.description = "USB serial port";
        if (kind == simulated_kind::esp32_s3)
        {
            chip->chip->usb_inside = true;
            device.vid = 0x303A;
            device.pid = 0x1001;
        }
        devices.push_back(device);

        device_owner owner;
        owner.list = [this]
        {
            const std::scoped_lock lock(mutex_);
            return devices;
        };
        owner.open =
            [this](const transport::executor_type& executor, const std::string&,
                   std::uint32_t baud) -> result<std::shared_ptr<transport>>
        {
            return std::shared_ptr<transport>(
                std::make_shared<chip_transport>(executor, chip, baud));
        };
        owner.stop_port = [this](const std::string& port) -> result<void>
        {
            const std::scoped_lock lock(mutex_);
            ports.push_back("stop " + port);
            return {};
        };
        owner.start_port = [this](const std::string& port)
        {
            const std::scoped_lock lock(mutex_);
            ports.push_back("start " + port);
        };
        hub_ = device_hub::create(std::move(owner));
        handlers_.push_back(hub_->make_point(context()));
        handlers_.push_back(
            make_file_point(context(), chosen_, slow_.get_executor()));
        plugin_ = std::make_unique<boards::boards_plugin>(
            [this](const api_message& message)
            {
                boost::asio::post(io_, [this, message] { route(message); });
                return true;
            },
            300ms);
        runner_ = std::thread([this] { io_.run(); });
        slow_runner_ = std::thread([this] { slow_.run(); });
        REQUIRE(plugin_->start());
        tell(panel_open_message{"boards"});
        see("the devices", [](const panel_view& view)
            { return view.lists.at(0).rows.size() == 1; });
    }

    ~bench()
    {
        try
        {
            // Studio goes first, as when it stops the plugin.
            std::promise<void> gone;
            boost::asio::post(io_,
                              [&]
                              {
                                  gone_ = true;
                                  handlers_.clear();
                                  gone.set_value();
                              });
            gone.get_future().wait();
            plugin_.reset();
            guard_.reset();
            runner_.join();
            slow_guard_.reset();
            slow_runner_.join();
        }
        catch (...)
        {
            // best effort, as at the end of any test.
        }
    }

    bench(const bench&) = delete;
    bench& operator=(const bench&) = delete;

    void choose()
    {
        event(panel_event_kind::select, "devices", "", "COM5");
        see("the choice", [](const panel_view& view)
            { return view.lists.at(0).selected == "COM5"; });
    }

    void set(const std::string& control, const std::string& json)
    {
        event(panel_event_kind::change, control, json);
    }

    void press(const std::string& action, const std::string& json = {},
               const std::string& row = {})
    {
        // As Studio does, which sends nothing for an action that is off.
        see("the action " + action,
            [&](const panel_view& view)
            {
                const auto found =
                    std::ranges::find(view.actions, action, &panel_action::id);
                return found != view.actions.end() && found->enabled;
            });
        event(panel_event_kind::action, action, json, row);
    }

    /// The user picks a file for an action or a control.
    std::string pick(const std::string& name, file_access access)
    {
        const std::string path = (folder_ / name).generic_string();
        boost::asio::post(io_, [this, path, access]
                          { chosen_->add(path, access, false); });
        return path;
    }

    void wait_for_status(const std::string& start)
    {
        see("the status \"" + start + "\"", [&](const panel_view& view)
            { return view.status.starts_with(start); });
    }

    void identify(const std::string& kind)
    {
        press("identify");
        wait_for_status("The board has a " + kind);
    }

    panel_view see(const std::string& what,
                   const std::function<bool(const panel_view&)>& wanted)
    {
        std::unique_lock lock(mutex_);
        if (!changed_.wait_for(lock, 20s,
                               [&] { return seen_ && wanted(*seen_); }) ||
            !seen_)
            throw vss_test::failure(
                "never saw " + what + "; the status is \"" +
                (seen_ ? seen_->status : std::string("none")) + "\" " +
                problem_);
        return *seen_;
    }

    static bool on(const panel_view& view, const std::string& action)
    {
        const auto found =
            std::ranges::find(view.actions, action, &panel_action::id);
        return found != view.actions.end() && found->enabled;
    }

    static std::string note(const panel_view& view, const std::string& id)
    {
        const auto found = std::ranges::find(view.notes, id, &panel_note::id);
        return found == view.notes.end() ? std::string() : found->text;
    }

    static std::string label(const panel_view& view, const std::string& id)
    {
        const auto found = std::ranges::find(view.notes, id, &panel_note::id);
        return found == view.notes.end() ? std::string() : found->label;
    }

    /// What a text control holds.
    static std::string text(const panel_view& view, const std::string& id)
    {
        const auto found =
            std::ranges::find(view.controls, id, &panel_control::id);
        return found == view.controls.end()
                   ? std::string()
                   : std::get<std::string>(found->value);
    }

    std::vector<std::string> port_story()
    {
        const std::scoped_lock lock(mutex_);
        return ports;
    }

    void device_is_held_by(const std::string& port)
    {
        {
            const std::scoped_lock lock(mutex_);
            devices.at(0).held_by = port;
        }
        press("refresh");
        see("who has it", [&](const panel_view& view)
            { return view.lists.at(0).rows.at(0).cells.at(3) == port; });
    }

    std::shared_ptr<wired_chip> chip;
    std::vector<listed_device> devices;
    std::vector<std::string> ports;

private:
    extension_context context()
    {
        extension_context out;
        out.plugin_id = "com.iainchesworthlabs.boards";
        out.granted = {permission::serial_devices, permission::serial_session,
                       permission::fs_read, permission::fs_write};
        out.executor = io_.get_executor();
        out.link.answer = [this](std::uint64_t re, api_message message)
        {
            message.re = re;
            if (!gone_)
                static_cast<void>(plugin_->take(message));
        };
        out.link.notify = [this](const api_message& message)
        {
            if (!gone_)
                static_cast<void>(plugin_->take(message));
        };
        return out;
    }

    void route(const api_message& message)
    {
        if (gone_)
            return;
        if (message.op == "hello")
        {
            hello_ack_message ack;
            ack.data_directory = folder_.generic_string();
            api_message answer;
            answer.op = "hello_ack";
            answer.re = message.id;
            answer.body = ack;
            static_cast<void>(plugin_->take(answer));
            return;
        }
        if (const auto state = decode_as<panel_state_message>(message))
        {
            std::string detail;
            const auto view = parse_panel_view(state->view, &detail);
            const std::scoped_lock lock(mutex_);
            if (view)
                seen_ = *view;
            else
                problem_ = "a view was refused: " + detail;
            changed_.notify_all();
            return;
        }
        for (const auto& each : handlers_)
            if (each->take(message))
                return;
    }

    template <class M> void tell(const M& body)
    {
        const auto message = encode_as(body);
        REQUIRE(message.has_value());
        boost::asio::post(io_, [this, message = *message]
                          { static_cast<void>(plugin_->take(message)); });
    }

    void event(panel_event_kind kind, const std::string& item,
               const std::string& json = {}, const std::string& row = {})
    {
        panel_event_message body;
        body.panel = "boards";
        body.kind = kind;
        body.item = item;
        body.value = json;
        body.row = row;
        tell(body);
    }

    fs::path folder_;
    /// Used on `io_` only.
    bool gone_ = false;
    boost::asio::io_context io_{1};
    boost::asio::io_context slow_{1};
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type>
        guard_{io_.get_executor()};
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type>
        slow_guard_{slow_.get_executor()};
    std::shared_ptr<chosen_paths> chosen_ = std::make_shared<chosen_paths>();
    std::shared_ptr<device_hub> hub_;
    std::vector<std::unique_ptr<extension_handler>> handlers_;
    std::unique_ptr<boards::boards_plugin> plugin_;

    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<panel_view> seen_;
    std::string problem_;
    std::thread runner_;
    std::thread slow_runner_;
};

std::string quoted(const std::string& text)
{
    return "\"" + text + "\"";
}

std::vector<std::uint8_t> pattern(std::size_t size, unsigned seed)
{
    std::vector<std::uint8_t> out(size);
    unsigned value = seed;
    for (auto& each : out)
    {
        value = value * 1103515245U + 12345U;
        each = static_cast<std::uint8_t>(value >> 16U);
    }
    return out;
}

void put_file(const fs::path& path, const std::vector<std::uint8_t>& bytes)
{
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

std::vector<std::uint8_t> file_bytes(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

constexpr std::uint32_t small_flash = 1U << 20;

} // namespace

TEST_CASE("boards plugin: back up, write and restore an ESP32, with its log")
{
    const scratch_folder folder;
    bench on(simulated_kind::esp32_c6, small_flash, folder.path);
    const auto before = pattern(small_flash, 1);
    on.chip->chip->flash() = before;
    on.choose();

    // Nothing can be written to a board that was not identified.
    REQUIRE(!bench::on(on.see("a view", [](const auto&) { return true; }),
                       "erase"));
    on.identify("ESP32-C6");

    on.set("listen", "true");
    on.wait_for_status("The log shows");

    on.press("back_up", quoted(on.pick("backup.bin", file_access::write)));
    on.wait_for_status("The plugin made a backup of the ESP32-C6 in "
                       "backup.bin (1 MB");
    REQUIRE(file_bytes(folder.path / "backup.bin") == before);

    const auto program = pattern(70001, 2);
    put_file(folder.path / "app.bin", program);
    on.set("image", quoted(on.pick("app.bin", file_access::read)));
    on.set("address", quoted("0x10000"));
    on.press("write");
    on.wait_for_status("The plugin wrote app.bin to the ESP32-C6 at 0x10000");
    const auto& flash = on.chip->chip->flash();
    REQUIRE(
        std::equal(program.begin(), program.end(), flash.begin() + 0x10000));
    REQUIRE(
        std::equal(before.begin(), before.begin() + 0x10000, flash.begin()));

    // The log went on by itself: what was done, then the new program.
    on.see("the log of the new program",
           [](const panel_view& view)
           {
               const std::string log = bench::note(view, "log");
               const auto wrote = log.find("--- The plugin wrote app.bin");
               return wrote != std::string::npos &&
                      log.find("program started", wrote) != std::string::npos;
           });

    on.press("restore", quoted(on.pick("backup.bin", file_access::read)));
    on.wait_for_status("The plugin restored backup.bin");
    REQUIRE(on.chip->chip->flash() == before);
}

TEST_CASE("boards plugin: a Beken chip is started by hand and keeps its "
          "start-up program")
{
    const scratch_folder folder;
    bench on(simulated_kind::bk7231t, 2U << 20, folder.path);
    const auto before = pattern(2U << 20, 3);
    on.chip->chip->flash() = before;
    on.chip->no_lines = true;
    on.choose();

    const auto by_hand = [&](const std::string& result)
    {
        on.wait_for_status("The plugin waits until the chip starts");
        // Until it is seen: the panel can be ahead of the library.
        for (int times = 0; times < 50; ++times)
        {
            {
                const std::scoped_lock lock(on.chip->mutex);
                on.chip->chip->power_cycle();
            }
            std::this_thread::sleep_for(100ms);
            try
            {
                static_cast<void>(
                    on.see("an answer", [](const panel_view& view)
                           { return view.badge != "action necessary"; }));
                break;
            }
            catch (const vss_test::failure&)
            {
                continue;
            }
        }
        on.wait_for_status(result);
    };
    on.press("identify");
    by_hand("The board has a BK7231T");

    // The chip waits in its start-up program, so nobody has to start it for
    // the next job, and the panel offers to start its own program.
    on.press("back_up", quoted(on.pick("t.bin", file_access::write)));
    on.wait_for_status("The plugin made a backup of the BK7231T");
    const auto ready = on.see("a view", [](const auto&) { return true; });
    REQUIRE_EQ(bench::text(ready, "address"), std::string("0x11000"));
    REQUIRE(bench::on(ready, "restart"));
    on.press("restart");
    on.wait_for_status("The BK7231T started its program");
    on.see("no reset, which the adapter can't do",
           [](const panel_view& seen) { return !bench::on(seen, "restart"); });

    put_file(folder.path / "ua.bin", pattern(5000, 4));
    on.set("image", quoted(on.pick("ua.bin", file_access::read)));
    on.press("write");
    by_hand("The plugin wrote ua.bin to the BK7231T at 0x11000");

    on.set("address", quoted("0x0"));
    on.press("write");
    by_hand("");
    on.see("the refusal",
           [](const panel_view& view) {
               return !view.status.starts_with("The plugin wrote") &&
                      view.badge.empty();
           });
    const auto& flash = on.chip->chip->flash();
    REQUIRE(
        std::equal(before.begin(), before.begin() + 0x11000, flash.begin()));
}

TEST_CASE("boards plugin: a chip that answers and starts again is awaited "
          "again")
{
    const scratch_folder folder;
    bench on(simulated_kind::bk7231n, 2U << 20, folder.path);
    on.chip->no_lines = true;
    on.chip->bounces = 1;
    on.choose();
    on.press("identify");
    on.wait_for_status("The plugin waits until the chip starts");
    const auto start = [&]
    {
        const std::scoped_lock lock(on.chip->mutex);
        on.chip->chip->faults.silent = false;
        on.chip->chip->power_cycle();
    };
    const auto bounced = [&]
    {
        const std::scoped_lock lock(on.chip->mutex);
        return on.chip->bounces == 0;
    };
    for (int times = 0; times < 50 && !bounced(); ++times)
    {
        start();
        std::this_thread::sleep_for(100ms);
    }
    REQUIRE(bounced());
    // Longer than the library tries to connect, which is 10 s.
    std::this_thread::sleep_for(10500ms);
    on.see("still waiting", [](const panel_view& view)
           { return view.badge == "action necessary"; });
    start();
    on.wait_for_status("The board has a BK7231N");
}

TEST_CASE("boards plugin: the port that uses a board is stopped only when the "
          "user says so")
{
    const scratch_folder folder;
    bench on(simulated_kind::esp32_s3, small_flash, folder.path);
    on.device_is_held_by("Meter");
    on.choose();
    on.press("identify");
    on.wait_for_status("The port \"Meter\" uses this board");
    REQUIRE(on.port_story().empty());

    on.set("take_over", "true");
    on.identify("ESP32-S3");
    on.see("the end", [&](const auto&) { return on.ports.size() == 2; });
    REQUIRE(on.port_story() ==
            std::vector<std::string>({"stop Meter", "start Meter"}));
}

TEST_CASE("boards plugin: a board with USB in the chip starts its program")
{
    const scratch_folder folder;
    bench on(simulated_kind::esp32_s3, small_flash, folder.path);
    on.choose();
    on.identify("ESP32-S3");
    on.set("listen", "true");
    on.wait_for_status("The log shows");
    on.press("clear_log");
    on.press("restart");
    on.see("the log of its program",
           [](const panel_view& view)
           {
               return std::ranges::any_of(view.notes,
                                          [](const panel_note& each)
                                          {
                                              return each.id == "log" &&
                                                     each.text.find(
                                                         "program started") !=
                                                         std::string::npos;
                                          });
           });
}

TEST_CASE("boards plugin: another board in the same place is not written")
{
    const scratch_folder folder;
    bench on(simulated_kind::esp32_c6, small_flash, folder.path);
    on.choose();
    on.identify("ESP32-C6");
    {
        const std::scoped_lock lock(on.chip->mutex);
        on.chip->chip = simulated_chip::make(simulated_kind::esp32_c6,
                                             small_flash, {2, 0, 0, 0, 0, 9});
        on.chip->chip->set_speed(115200);
        on.chip->chip->flash() = pattern(small_flash, 5);
    }
    on.press("erase");
    on.wait_for_status("The plugin did not write to the board. This is not the "
                       "board");
    REQUIRE(on.chip->chip->flash() == pattern(small_flash, 5));
}

TEST_CASE("boards plugin: stop, and a file that is not a backup")
{
    const scratch_folder folder;
    bench on(simulated_kind::bk7231n, 2U << 20, folder.path);
    on.chip->no_lines = true;
    on.choose();
    on.set("family", quoted("beken"));
    on.press("identify");
    on.wait_for_status("The plugin waits until the chip starts");
    on.press("stop");
    on.wait_for_status("You stopped the job.");

    // With the reset pin on RTS nobody has to do anything, or to say what
    // kind of chip it is.
    {
        const std::scoped_lock lock(on.chip->mutex);
        on.chip->no_lines = false;
    }
    on.set("family", quoted("auto"));
    on.identify("BK7231N");
    put_file(folder.path / "other.bin", pattern(4096, 6));
    on.press("restore", quoted(on.pick("other.bin", file_access::read)));
    on.wait_for_status("This file is not a backup of this board");
}

TEST_CASE("boards plugin: a person who gets no answer is told what to check")
{
    const scratch_folder folder;
    bench on(simulated_kind::bk7231n, 2U << 20, folder.path);
    on.chip->no_lines = true;
    on.choose();
    on.set("family", quoted("beken"));
    on.press("identify");
    on.see("what to do",
           [](const panel_view& view)
           {
               return bench::label(view, "about")
                   .starts_with("Disconnect the power of the board");
           });
    on.see("what to check",
           [](const panel_view& view)
           {
               const std::string text = bench::note(view, "about");
               return text.find("The adapter received no data") !=
                          std::string::npos &&
                      text.find("TX is TX1 (P11)") != std::string::npos;
           });
    on.press("stop");
    on.wait_for_status("You stopped the job.");

    on.press("test_adapter");
    on.wait_for_status("The adapter received no data.");
    {
        const std::scoped_lock lock(on.chip->mutex);
        on.chip->joined = true;
    }
    on.press("test_adapter");
    on.wait_for_status("The adapter operates correctly");
}

TEST_CASE("boards plugin: a file says where it goes, and one for another chip "
          "is not written")
{
    const scratch_folder folder;
    bench on(simulated_kind::esp32_c6, small_flash, folder.path);
    on.choose();
    on.identify("ESP32-C6");

    // The start of a program: its chip is a number in its header.
    auto program = pattern(0x9000, 8);
    std::fill_n(program.begin(), 32, std::uint8_t{0});
    program[0] = 0xE9;
    program[12] = 13;
    put_file(folder.path / "c6.bin", program);
    program[12] = 9;
    put_file(folder.path / "s3.bin", program);

    on.set("image", quoted(on.pick("c6.bin", file_access::read)));
    on.see("what the file is",
           [](const panel_view& view)
           {
               return bench::note(view, "file") ==
                          "A program for the ESP32-C6." &&
                      bench::text(view, "address") == "0x10000" &&
                      bench::on(view, "write");
           });
    on.set("image", quoted(on.pick("s3.bin", file_access::read)));
    on.see("the refusal",
           [](const panel_view& view)
           {
               return bench::note(view, "file")
                          .starts_with("This file is for the ESP32-S3") &&
                      !bench::on(view, "write");
           });
}

TEST_CASE("boards plugin: a UF2 file is written where it says")
{
    const scratch_folder folder;
    bench on(simulated_kind::bk7231n, 2U << 20, folder.path);
    on.choose();
    on.identify("BK7231N");

    const auto number =
        [](std::vector<std::uint8_t>& into, std::size_t at, std::uint32_t value)
    {
        for (unsigned each = 0; each < 4; ++each)
            into[at + each] = static_cast<std::uint8_t>(value >> (8 * each));
    };
    // The table with the partition "app", then a block for it.
    std::vector<std::uint8_t> file(1024, 0);
    for (std::uint32_t block = 0; block < 2; ++block)
    {
        const std::size_t at = block * std::size_t{512};
        number(file, at, 0x0A324655);
        number(file, at + 4, 0x9E5D5157);
        number(file, at + 8, 0xA000);
        number(file, at + 20, block);
        number(file, at + 24, 2);
        number(file, at + 28, 0x7B3EF230);
        number(file, at + 508, 0x0AB16F30);
    }
    const std::string app = "app";
    number(file, 32, 0x8288EDU << 8 | 52U);
    number(file, 36, 0x45503130);
    std::copy(app.begin(), app.end(), file.begin() + 40);
    number(file, 72, 0x11000);
    number(file, 76, 0x121000);
    const auto program = pattern(256, 9);
    number(file, 512 + 16, 256);
    std::copy(program.begin(), program.end(), file.begin() + 544);
    number(file, 800, 0xC0EE0CU << 8 | 11U);
    file[805] = 1;
    std::copy(app.begin(), app.end(), file.begin() + 807);
    put_file(folder.path / "kitchen.uf2", file);

    on.set("image", quoted(on.pick("kitchen.uf2", file_access::read)));
    on.see("no question for an address",
           [](const panel_view& view)
           {
               return bench::note(view, "file")
                          .starts_with("A program for the BK7231N") &&
                      std::ranges::find(view.controls, "address",
                                        &panel_control::id) ==
                          view.controls.end();
           });
    on.press("write");
    on.wait_for_status(
        "The plugin wrote kitchen.uf2 to the BK7231N at 0x11000");
    const std::scoped_lock lock(on.chip->mutex);
    const auto& flash = on.chip->chip->flash();
    REQUIRE(
        std::equal(program.begin(), program.end(), flash.begin() + 0x11000));
}

TEST_CASE("boards plugin: a board keeps its name")
{
    const scratch_folder folder;
    {
        bench on(simulated_kind::esp32_c6, small_flash, folder.path);
        on.choose();
        on.press("name", quoted("Kitchen"), "COM5");
        on.identify("ESP32-C6");
    }
    bench on(simulated_kind::esp32_c6, small_flash, folder.path);
    const auto view = on.see("a view", [](const auto&) { return true; });
    REQUIRE_EQ(view.lists.at(0).rows.at(0).cells.at(1), std::string("Kitchen"));
    REQUIRE_EQ(view.lists.at(0).rows.at(0).cells.at(2),
               std::string("ESP32-C6 02:00:00:00:00:01"));
}

TEST_CASE("boards plugin: a log as text and as bytes")
{
    boards::device_log log;
    const std::string text = "\x1b[0;32mI (31) boot\x1b[0m\r\n\x01ok";
    log.add(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    REQUIRE_EQ(log.text(4096), std::string("I (31) boot\n.ok"));
    log.mark("Wrote it");
    REQUIRE(log.text(4096).ends_with(".ok\n--- Wrote it\n"));
    log.clear();
    const std::vector<std::uint8_t> frame{0x55, 0xAA, 0x00, 0x00, 0x41};
    log.add(frame.data(), frame.size());
    REQUIRE(log.hex(4096).starts_with("55 AA 00 00 41 "));
    REQUIRE(log.hex(4096).ends_with(" U...A\n"));
    for (int times = 0; times < 300000; ++times)
        log.add(frame.data(), frame.size());
    REQUIRE(log.hex(4096).size() <= 4096);
    REQUIRE(log.text(4096).size() <= 4096);
}

TEST_CASE("boards plugin: the program itself identifies a board without delay")
{
    // The program as the host starts it, with its real channel.  On Windows a
    // read that waits there must not hold up what the plugin sends, or the
    // chip has given up by the time it is asked.
    const scratch_folder folder;
    const auto chip =
        std::make_shared<wired_chip>(simulated_kind::esp32_c6, small_flash);
    boost::asio::io_context io(1);
    boost::asio::io_context slow(1);
    auto guard = boost::asio::make_work_guard(io);
    auto slow_guard = boost::asio::make_work_guard(slow);

    // One device, which has the simulated chip.
    device_owner owner;
    owner.list = []
    {
        listed_device device;
        device.path = "COM5";
        device.identity = "usb-1";
        return std::vector<listed_device>{device};
    };
    owner.open =
        [chip](const transport::executor_type& executor, const std::string&,
               std::uint32_t baud) -> result<std::shared_ptr<transport>>
    {
        return std::shared_ptr<transport>(
            std::make_shared<chip_transport>(executor, chip, baud));
    };
    owner.stop_port = [](const std::string&) -> result<void> { return {}; };
    owner.start_port = [](const std::string&) {};
    auto hub = device_hub::create(std::move(owner));
    auto panels = panel_hub::create();

    const fs::path plugin_folder = VSS_BOARDS_PLUGIN_FOLDER;
    service_options options;
    plugin_root root;
    root.directory = plugin_folder.parent_path();
    root.scope = plugin_scope::for_user;
    options.roots.push_back(root);
    options.computer.program_directory = folder.path;
    options.computer.trust_file = folder.path / "trust.json";
    options.plan.data_root = folder.path / "data";
    options.plan.seed = 1;
    options.plan.capabilities = {std::string(device_session_capability),
                                 std::string(chosen_files_capability)};
    options.extensions = [&](const extension_context& context)
    {
        std::vector<std::unique_ptr<extension_handler>> out;
        const auto chosen = std::make_shared<chosen_paths>();
        out.push_back(panels->make_point(context, chosen));
        out.push_back(make_file_point(context, chosen, slow.get_executor()));
        out.push_back(hub->make_point(context));
        return out;
    };
    auto service = plugin_service::create(
        io.get_executor(), slow.get_executor(), std::move(options));
    service->rescan();
    std::thread runner([&] { io.run(); });
    std::thread slow_runner([&] { slow.run(); });

    const std::string id = "com.iainchesworthlabs.boards";
    const auto soon = [](const std::function<bool()>& done,
                         std::chrono::steady_clock::duration most)
    {
        const auto until = std::chrono::steady_clock::now() + most;
        while (!done())
        {
            if (std::chrono::steady_clock::now() > until)
                return false;
            std::this_thread::sleep_for(5ms);
        }
        return true;
    };
    // Find the plugin and permit all that it asks for.
    std::string status;
    const bool found = soon(
        [&]
        {
            const auto now = service->snapshot();
            return std::ranges::any_of(now->plugins,
                                       [&](const service_plugin& each)
                                       {
                                           if (each.id != id || !each.declared)
                                               return false;
                                           plugin_decision decision;
                                           decision.plugin_id = id;
                                           decision.hash = each.hash;
                                           decision.key_id = each.key_id;
                                           if (each.level)
                                               decision.level = *each.level;
                                           decision.enabled = true;
                                           for (const auto& asked : each.asked)
                                               decision.granted.push_back(
                                                   asked.name);
                                           decision.run_without_sandbox = true;
                                           service->decide(decision);
                                           return true;
                                       });
        },
        30s);
    const auto wait_for = [&](const std::function<bool(const panel_view&)>& ok,
                              std::chrono::steady_clock::duration most)
    {
        return soon(
            [&]
            {
                const auto view = panels->last_view(id, "boards");
                if (!view)
                    return false;
                status = view->status;
                return ok(*view);
            },
            most);
    };
    const bool opened =
        found && soon([&] { return panels->open(id, "boards"); }, 30s) &&
        wait_for([](const panel_view& view)
                 { return view.lists.at(0).rows.size() == 1; }, 30s);

    // Select the device. The answer must come without a wait.
    panel_event_message event;
    event.panel = "boards";
    event.kind = panel_event_kind::select;
    event.item = "devices";
    event.row = "COM5";
    const auto began = std::chrono::steady_clock::now();
    if (opened)
        panels->send_event(id, event);
    const bool chosen =
        opened && wait_for([](const panel_view& view)
                           { return bench::on(view, "identify"); }, 30s);
    const auto answer_took = std::chrono::steady_clock::now() - began;
    event.kind = panel_event_kind::action;
    event.item = "identify";
    event.row.clear();
    if (chosen)
        panels->send_event(id, event);
    const bool identified =
        chosen &&
        wait_for(
            [](const panel_view& view)
            { return view.status.starts_with("The board has a ESP32-C6"); },
            30s);

    // Stop it all before the first check, which can end the test.
    std::promise<void> gone;
    service->shut_down([&] { gone.set_value(); });
    gone.get_future().wait_for(10s);
    hub.reset();
    io.stop();
    slow.stop();
    runner.join();
    slow_runner.join();

    REQUIRE(found);
    REQUIRE(opened);
    REQUIRE(chosen);
    REQUIRE(answer_took < 2s);
    REQUIRE_EQ(identified ? std::string("identified") : status,
               std::string("identified"));
}
