//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The plugin: the panel, and the work it starts.
//
// Two threads.  The one that reads the channel calls `take`, which only
// changes what the panel holds and puts work in a queue.  The worker does the
// work, one thing at a time, and between two things it reads the log of the
// board when the user asked for that.
//

#pragma once

#include "board_names.hpp"
#include "device_log.hpp"
#include "device_port.hpp"
#include "host_link.hpp"

#include <board_flasher.hpp>
#include <program_file.hpp>
#include <vss/plugin/api_device.hpp>
#include <vss/plugin/api_file.hpp>
#include <vss/plugin/api_panel.hpp>
#include <vss/plugin/panel_view.hpp>
#include <vss/plugin/protocol.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace boards
{

class boards_plugin
{
public:
    /// `help_after`: when a person who has to do something, and gets no
    /// answer from the board, is told what to check.
    explicit boards_plugin(
        host_link::send_function send,
        std::chrono::milliseconds help_after = std::chrono::seconds(20));
    ~boards_plugin();
    boards_plugin(const boards_plugin&) = delete;
    boards_plugin& operator=(const boards_plugin&) = delete;

    /// Sends the "hello".
    bool start();
    /// One message of the host.  False: the plugin is to end now.
    bool take(const vss::plugin::api_message& message);

private:
    enum class job_kind
    {
        identify,
        back_up,
        write,
        restore,
        erase,
        restart,
        test_adapter
    };

    /// Everything a job needs, as it was when the user pressed the button.
    struct job
    {
        job_kind kind = job_kind::identify;
        vss::plugin::listed_device device;
        /// None: find it out.
        std::optional<board_flasher::family> family;
        /// How the chip gets into its start-up program: through its own USB
        /// port, or else first through DTR and RTS, then by a person.
        bool usb_inside = false;
        bool lines = false;
        bool person = false;
        std::uint32_t speed = 0;
        bool take_over = false;
        std::string file;
        std::uint32_t address = 0;
        /// What was identified at this device before.
        std::optional<board_flasher::board_info> expected;
    };

    // The reading thread.
    void greeted(const vss::plugin::hello_ack_message& ack);
    void take_event(const vss::plugin::panel_event_message& event);
    void change(const std::string& item, const std::string& value);
    void press(const std::string& item, const std::string& value,
               const std::string& row);
    void begin(job_kind kind, const std::string& file = {});
    void queue(std::function<void()> work);

    // The worker.
    void work();
    void refresh();
    void follow_log();
    void stop_listening(const std::string& why);
    void run(const job& what);
    /// Finds the chip and connects to it.  Waits for a person again when the
    /// chip answers and is then gone.
    std::unique_ptr<board_flasher::board> connect(const job& what,
                                                  bool& by_person);
    std::string perform(const job& what);
    /// Finds the chip, and says how to connect to it and whether a person had
    /// to start it.
    std::pair<board_flasher::connect_options, bool> reach(const job& what);
    std::string do_test_adapter(const job& what);
    std::string do_back_up(const job& what, board_flasher::board& board);
    /// What a write or a restore puts where.  Throws when the file is not
    /// one for the board.
    std::vector<board_flasher::file_part> parts_of(const job& what);
    std::string do_write(const job& what, board_flasher::board& board,
                         const std::vector<board_flasher::file_part>& parts);
    void open_port(const vss::plugin::listed_device& device, std::uint32_t baud,
                   bool take_over);
    void close_port();
    /// The start of it, at most `most` bytes, and how large it is.
    std::pair<std::vector<std::uint8_t>, std::uint64_t>
    read_start(const std::string& path, std::uint64_t most);
    std::vector<std::uint8_t> read_file(const std::string& path);
    void look_at(const std::string& path);
    void drop_file(const vss::plugin::file_close_message& close) noexcept;
    void save_log(const std::string& path);
    board_flasher::progress progress(std::string text, std::uint64_t before,
                                     std::uint64_t total);
    /// Throws when the user pressed Stop or the plugin ends.
    void check_stop();
    /// Says more when a person has to do something and nothing comes of it.
    void help_waiting();
    /// Sends the view when it changed and the last one is long enough ago.
    /// The worker calls it all the time, also while it waits.
    void show();
    /// How to wait for Studio while the panel goes on.
    boards::waiting
    waiting(std::chrono::milliseconds patience = std::chrono::seconds(10));
    void mark(const std::string& text);
    void say(std::string text);

    // Any thread.
    /// The panel has to be drawn again.
    void publish();
    vss::plugin::panel_view view() const;
    vss::plugin::panel_note card(const vss::plugin::listed_device* device,
                                 const board_flasher::board_info* info) const;
    const vss::plugin::listed_device* chosen() const;
    /// Where a program goes on this kind of chip.  With `mutex_`.
    void use_default_address();
    bool is_beken(const board_flasher::board_info* info) const;

    const std::chrono::milliseconds help_after_;
    host_link link_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> ending_{false};
    std::atomic<bool> dirty_{false};

    /// The port is the worker's; the reading thread gives it bytes.
    std::mutex port_mutex_;
    std::shared_ptr<device_port> port_;
    /// The speed of the port while it is used for the log.
    std::uint32_t port_baud_ = 0;
    vss::plugin::listed_device port_device_;
    /// What the port had received when the wait for a person began.
    std::uint64_t heard_before_ = 0;
    std::chrono::steady_clock::time_point next_publish_;

    /// Everything below.
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::function<void()>> queue_;
    std::chrono::steady_clock::time_point next_refresh_;
    std::chrono::steady_clock::time_point next_try_;
    bool panel_open_ = false;
    bool busy_ = false;
    bool waiting_for_person_ = false;
    std::chrono::steady_clock::time_point waiting_since_;
    /// Nobody answered for a while; `heard_` says whether anything came in.
    bool waiting_long_ = false;
    bool heard_ = false;
    /// The last job at the chosen board failed, and what to look at.
    bool failed_ = false;
    std::string trouble_;
    std::vector<vss::plugin::listed_device> devices_;
    std::string selected_;
    /// The path of the device that `port_` has, or empty.
    std::string holding_;
    std::map<std::string, board_flasher::board_info> identified_;
    /// How the last job got to a chip.
    struct way
    {
        bool by_person = false;
        /// The chip waits in its start-up program for the next job.
        bool waits = false;
    };
    std::map<std::string, way> reached_;
    /// The boards that were backed up since the plugin started.
    std::set<std::string> backed_up_;
    board_names names_;
    std::string status_;
    std::optional<double> progress_;
    std::string family_ = "auto";
    std::string reset_ = "auto";
    std::string speed_ = "460800";
    bool take_over_ = false;
    std::string image_;
    /// What `image_` is, once it was looked at, or why it can't be read.
    std::optional<board_flasher::file_facts> file_;
    std::string file_problem_;
    std::string address_ = "0x0";
    /// The user wrote the address after choosing the file.
    bool address_chosen_ = false;
    bool listening_ = false;
    std::int64_t log_baud_ = 115200;
    bool log_hex_ = false;
    device_log log_;

    std::thread worker_;
};

} // namespace boards
