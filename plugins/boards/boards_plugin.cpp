//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "boards_plugin.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <string_view>
#include <utility>
#include <variant>

namespace boards
{

using namespace std::chrono_literals;
using namespace vss::plugin;
namespace flasher = board_flasher;
namespace json = boost::json;
using clock_type = std::chrono::steady_clock;

namespace
{

constexpr const char* panel_id = "boards";
constexpr std::uint32_t start_baud = 115200;
/// Studio drops what comes faster than a few views in a second.
constexpr std::chrono::milliseconds view_pause{300};
constexpr std::uint32_t backup_part = std::uint32_t{256} * 1024;
/// What of the log fits the note of the panel.
constexpr std::size_t log_shown = max_panel_note_text;

/// RTS is on the reset pin.
const std::vector<flasher::line_step> press_reset{{false, true, 100ms},
                                                  {false, false, 0ms}};

/// The user pressed Stop, or the plugin ends.
struct stopped
{
};

/// What the user asked for can't be done; the text says why.
class not_possible : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

std::string hex_text(std::uint32_t value)
{
    std::array<char, 8> digits{};
    const auto end =
        std::to_chars(digits.data(), digits.data() + digits.size(), value, 16);
    std::string out(digits.data(), end.ptr);
    std::ranges::transform(out, out.begin(), [](char each)
                           { return each >= 'a' ? char(each - 32) : each; });
    return "0x" + out;
}

/// "0x11000", "11000h" or "69632".
std::optional<std::uint32_t> address_of(std::string_view text)
{
    while (!text.empty() && text.front() == ' ')
        text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ')
        text.remove_suffix(1);
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X"))
    {
        text.remove_prefix(2);
        base = 16;
    }
    else if (text.ends_with('h') || text.ends_with('H'))
    {
        text.remove_suffix(1);
        base = 16;
    }
    std::uint32_t value = 0;
    const auto end =
        std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || end.ec != std::errc{} ||
        end.ptr != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::string size_text(std::uint64_t bytes)
{
    constexpr std::uint64_t kib = 1024;
    if (bytes >= kib * kib && bytes % (kib * kib) == 0)
        return std::to_string(bytes / (kib * kib)) + " MB";
    if (bytes >= kib)
        return std::to_string((bytes + kib / 2) / kib) + " KB";
    return std::to_string(bytes) + " bytes";
}

/// Cuts a text to what a member of a view may hold, and leaves out what a
/// view may not hold.
std::string fitting(std::string_view text, std::size_t most)
{
    std::string out;
    for (const char each : text)
    {
        if (out.size() == most)
            break;
        const auto value = static_cast<unsigned char>(each);
        out.push_back(value >= 0x20 && value < 0x7F ? each : '?');
    }
    return out;
}

/// The last part of a path, of this or another system.
std::string file_name(std::string_view path)
{
    const std::size_t at = path.find_last_of("/\\");
    return std::string(at == std::string_view::npos ? path
                                                    : path.substr(at + 1));
}

/// What a device is known by: what the system says it is, or its path.
const std::string& identity_of(const listed_device& device)
{
    return device.identity.empty() ? device.path : device.identity;
}

bool same_board(const flasher::board_info& one, const flasher::board_info& two)
{
    return one.kind == two.kind && one.chip == two.chip && one.mac == two.mac &&
           one.flash_size == two.flash_size;
}

void raise_speed(flasher::board& board, std::uint32_t speed)
{
    try
    {
        board.set_speed(speed);
    }
    catch (const flasher::flash_error& error)
    {
        // Such as the ESP8266, which keeps the speed it has.
        if (error.code() != flasher::problem::unsupported)
            throw;
    }
}

std::string what_to_do_by_hand(flasher::family family)
{
    if (family == flasher::family::beken)
        return "Take the power off the board, wait a second and give it back.";
    return "Hold BOOT on the board, press and release RESET, then let go of "
           "BOOT.";
}

/// Why a job failed, in one line, with what to look at.
std::string explain(const flasher::flash_error& error, const auto& what)
{
    std::string out = error.what();
    if (error.code() == flasher::problem::no_answer)
    {
        out = "The chip did not answer. Check the power, the ground, and that "
              "TX goes to RX and RX to TX";
        out += what.family == flasher::family::beken
                   ? ". Choose Espressif if it is an ESP32."
                   : ". Try \"By hand\" if the adapter has no reset lines.";
    }
    return out;
}

} // namespace

// -- start and end -----------------------------------------------------------

boards_plugin::boards_plugin(host_link::send_function send)
    : link_(std::move(send))
{
}

boards_plugin::~boards_plugin()
{
    {
        const std::scoped_lock lock(mutex_);
        ending_ = true;
        stop_ = true;
        changed_.notify_all();
    }
    link_.end();
    if (worker_.joinable())
        worker_.join();
}

bool boards_plugin::start()
{
    hello_message body;
    body.api = plugin_api_version;
    body.plugin_id = "com.iainchesworthlabs.boards";
    body.version = "0.1.0";
    api_message message;
    message.op = "hello";
    message.id = 1;
    message.body = std::move(body);
    return link_.send(message);
}

bool boards_plugin::take(const api_message& message)
{
    if (const auto* const ack = std::get_if<hello_ack_message>(&message.body))
    {
        greeted(*ack);
        return true;
    }
    if (std::holds_alternative<ping_message>(message.body))
    {
        api_message answer;
        answer.op = "pong";
        answer.re = message.id;
        answer.body = pong_message{};
        return link_.send(answer);
    }
    if (std::holds_alternative<shutdown_message>(message.body))
    {
        api_message answer;
        answer.op = "bye";
        answer.re = message.id;
        answer.body = bye_message{};
        static_cast<void>(link_.send(answer));
        return false;
    }
    if (message.re != 0)
    {
        link_.take_answer(message);
        return true;
    }
    if (const auto data = decode_as<device_data_message>(message))
    {
        const std::scoped_lock lock(port_mutex_);
        if (port_)
            port_->take(*data);
        return true;
    }
    if (const auto closed = decode_as<device_closed_message>(message))
    {
        const std::scoped_lock lock(port_mutex_);
        if (port_)
            port_->closed(*closed);
        return true;
    }
    if (const auto event = decode_as<panel_event_message>(message))
    {
        take_event(*event);
        return true;
    }
    if (message.op == panel_open_message::op() ||
        message.op == panel_close_message::op())
    {
        {
            const std::scoped_lock lock(mutex_);
            panel_open_ = message.op == panel_open_message::op();
            changed_.notify_all();
        }
        publish();
        return true;
    }
    if (message.id != 0)
        return link_.send(make_error(message.id, api_errc::unknown_op,
                                     "the plugin does not do this"));
    return true;
}

void boards_plugin::greeted(const hello_ack_message& ack)
{
    const std::scoped_lock lock(mutex_);
    if (worker_.joinable())
        return;
    // The folder is UTF-8 whatever the system's own encoding is.
    names_ = board_names(std::filesystem::path(
        std::u8string(ack.data_directory.begin(), ack.data_directory.end())));
    worker_ = std::thread([this] { work(); });
}

// -- what the user does ------------------------------------------------------

void boards_plugin::take_event(const panel_event_message& event)
{
    std::string text;
    if (!event.value.empty())
    {
        boost::system::error_code failed;
        const json::value value = json::parse(event.value, failed);
        if (failed)
            return;
        if (const json::string* const in = value.if_string())
            text = *in;
        else if (const bool* const flag = value.if_bool())
            text = *flag ? "true" : "false";
        else if (value.is_number())
            text = std::to_string(value.to_number<std::int64_t>(failed));
    }
    switch (event.kind)
    {
    case panel_event_kind::change:
        change(event.item, text);
        break;
    case panel_event_kind::select:
    {
        const std::scoped_lock lock(mutex_);
        if (!busy_ && event.item == "devices")
        {
            selected_ = event.row;
            if (const auto* const device = chosen())
            {
                const std::string chip = names_.at(identity_of(*device)).chip;
                if (!chip.empty())
                    family_ = chip.starts_with("BK") ? "beken" : "esp";
            }
            changed_.notify_all();
        }
        break;
    }
    case panel_event_kind::action:
        press(event.item, text, event.row);
        break;
    case panel_event_kind::place:
        break;
    }
    publish();
}

void boards_plugin::change(const std::string& item, const std::string& value)
{
    const std::scoped_lock lock(mutex_);
    const auto one_of = [&](std::initializer_list<std::string_view> known)
    { return std::ranges::find(known, value) != known.end(); };
    if (item == "family" && one_of({"esp", "beken"}))
    {
        family_ = value;
        // Where a program goes, unless the user wrote something else.
        if (address_ == "0x0" && value == "beken")
            address_ = "0x11000";
        else if (address_ == "0x11000" && value == "esp")
            address_ = "0x0";
    }
    else if (item == "reset" && one_of({"auto", "lines", "usb", "hand"}))
        reset_ = value;
    else if (item == "speed" &&
             one_of({"115200", "230400", "460800", "921600"}))
        speed_ = value;
    else if (item == "take_over")
        take_over_ = value == "true";
    else if (item == "image")
        image_ = value;
    else if (item == "address")
        address_ = value;
    else if (item == "listen")
    {
        listening_ = value == "true";
        next_try_ = {};
        // A log that can't start says so itself.
        if (!busy_)
            status_ = listening_ ? "Opening the log." : "The log is stopped.";
    }
    else if (item == "log_baud")
    {
        std::int64_t baud = 0;
        std::from_chars(value.data(), value.data() + value.size(), baud);
        if (baud >= 300 && baud <= 4000000)
            log_baud_ = baud;
    }
    else if (item == "log_hex")
        log_hex_ = value == "true";
    changed_.notify_all();
}

void boards_plugin::press(const std::string& item, const std::string& value,
                          const std::string& row)
{
    if (item == "identify")
        begin(job_kind::identify);
    else if (item == "back_up")
        begin(job_kind::back_up, value);
    else if (item == "write")
    {
        std::string file;
        {
            const std::scoped_lock lock(mutex_);
            file = image_;
        }
        begin(job_kind::write, file);
    }
    else if (item == "restore")
        begin(job_kind::restore, value);
    else if (item == "erase")
        begin(job_kind::erase);
    else if (item == "restart")
        begin(job_kind::restart);
    else if (item == "stop")
        stop_ = true;
    else if (item == "save_log")
        queue([this, value] { save_log(value); });
    else if (item == "clear_log")
    {
        const std::scoped_lock lock(mutex_);
        log_.clear();
    }
    else if (item == "refresh")
    {
        const std::scoped_lock lock(mutex_);
        next_refresh_ = {};
        changed_.notify_all();
    }
    else if (item == "name")
    {
        const std::scoped_lock lock(mutex_);
        const auto device =
            std::ranges::find(devices_, row, &listed_device::path);
        if (device != devices_.end())
            names_.rename(identity_of(*device),
                          fitting(value, max_panel_cell / 2));
    }
}

void boards_plugin::queue(std::function<void()> work)
{
    const std::scoped_lock lock(mutex_);
    queue_.push_back(std::move(work));
    changed_.notify_all();
}

void boards_plugin::begin(job_kind kind, const std::string& file)
{
    const std::scoped_lock lock(mutex_);
    const listed_device* const device = chosen();
    if (busy_ || device == nullptr)
        return;

    job what;
    what.kind = kind;
    what.device = *device;
    what.file = file;
    what.family =
        family_ == "beken" ? flasher::family::beken : flasher::family::esp;
    const bool usb_inside = what.family == flasher::family::esp &&
                            device->vid == 0x303AU && device->pid == 0x1001U;
    if (reset_ == "hand" ||
        (reset_ == "auto" && what.family == flasher::family::beken))
        what.reset = flasher::reset_kind::by_hand;
    else if (reset_ == "usb" || (reset_ == "auto" && usb_inside))
        what.reset = flasher::reset_kind::usb_inside;
    what.take_over = take_over_;
    std::from_chars(speed_.data(), speed_.data() + speed_.size(), what.speed);
    if (const auto known = identified_.find(identity_of(*device));
        known != identified_.end())
        what.expected = known->second;
    if (kind != job_kind::identify && kind != job_kind::restart &&
        kind != job_kind::back_up && !what.expected)
        return;
    if (kind == job_kind::write)
    {
        const auto address = address_of(address_);
        if (!address || file.empty())
        {
            status_ = file.empty()
                          ? "Choose the program to write first."
                          : "The address must be a number such as 0x10000.";
            return;
        }
        what.address = *address;
    }
    if ((kind == job_kind::back_up || kind == job_kind::restore) &&
        file.empty())
        return;
    busy_ = true;
    stop_ = false;
    queue_.push_back([this, what] { run(what); });
    changed_.notify_all();
}

// -- the worker --------------------------------------------------------------

void boards_plugin::work()
{
    while (!ending_)
    {
        std::function<void()> next;
        bool listen = false;
        bool look = false;
        {
            std::unique_lock lock(mutex_);
            const auto now = clock_type::now();
            const bool retry = listening_ && now >= next_try_;
            const std::chrono::milliseconds pause =
                port_ != nullptr || retry ? 0ms : 200ms;
            const auto due = [&]
            {
                return ending_ || !queue_.empty() ||
                       (dirty_ && clock_type::now() >= next_publish_);
            };
            changed_.wait_for(lock, dirty_ ? std::min(pause, 50ms) : pause,
                              due);
            if (!queue_.empty())
            {
                next = std::move(queue_.front());
                queue_.pop_front();
            }
            listen = listening_ || port_ != nullptr;
            // Looking for devices can take a while, which a log can't wait
            // for; it still finds its own device when that comes back.
            look = panel_open_ && clock_type::now() >= next_refresh_;
        }
        if (ending_)
            break;
        show();
        try
        {
            if (next)
                next();
            else if (look)
                refresh();
            else if (listen)
                follow_log();
        }
        catch (const stopped&)
        {
            continue;
        }
        catch (const std::exception& error)
        {
            say(error.what());
        }
    }
    close_port();
}

void boards_plugin::refresh()
{
    {
        const std::scoped_lock lock(mutex_);
        next_refresh_ = clock_type::now() + 3s;
    }
    auto found = link_.ask_for<device_list_result_message>(
        device_list_message{}, waiting(15s));
    // A path that is too long to name a row can't be chosen.
    std::erase_if(found.devices, [](const listed_device& each)
                  { return each.path.size() > max_panel_row_id; });
    {
        const std::scoped_lock lock(mutex_);
        if (found.devices == devices_)
            return;
        // What was chosen stays chosen when the system calls it something
        // else now.
        if (const auto* const before = chosen();
            before != nullptr && !before->identity.empty())
        {
            const auto now = std::ranges::find(found.devices, before->identity,
                                               &listed_device::identity);
            if (now != found.devices.end())
                selected_ = now->path;
        }
        devices_ = std::move(found.devices);
    }
    publish();
}

const listed_device* boards_plugin::chosen() const
{
    const auto found =
        std::ranges::find(devices_, selected_, &listed_device::path);
    return found == devices_.end() ? nullptr : &*found;
}

void boards_plugin::check_stop()
{
    show();
    if (stop_ || ending_)
        throw stopped{};
}

boards::waiting boards_plugin::waiting(std::chrono::milliseconds patience)
{
    boards::waiting out;
    out.patience = patience;
    out.meanwhile = [this] { show(); };
    return out;
}

void boards_plugin::say(std::string text)
{
    {
        const std::scoped_lock lock(mutex_);
        status_ = std::move(text);
    }
    publish();
}

void boards_plugin::mark(const std::string& text)
{
    const std::scoped_lock lock(mutex_);
    log_.mark(text);
}

void boards_plugin::open_port(const listed_device& device, std::uint32_t baud,
                              bool take_over)
{
    close_port();
    device_open_message how;
    how.path = device.path;
    how.identity = device.identity;
    how.baud = baud;
    how.take_over = take_over;
    auto port = std::make_shared<device_port>(link_, [this] { check_stop(); });
    {
        // Before it is open: its first bytes come right after the answer.
        const std::scoped_lock lock(port_mutex_);
        port_ = port;
    }
    try
    {
        port->open(how);
    }
    catch (...)
    {
        const std::scoped_lock lock(port_mutex_);
        port_.reset();
        throw;
    }
    port_device_ = device;
    port_baud_ = baud;
    const std::scoped_lock lock(mutex_);
    holding_ = device.path;
}

void boards_plugin::close_port()
{
    std::shared_ptr<device_port> port;
    {
        const std::scoped_lock lock(port_mutex_);
        port = port_;
    }
    if (port)
        port->close();
    const std::scoped_lock lock(port_mutex_, mutex_);
    port_.reset();
    holding_.clear();
}

// -- the log -----------------------------------------------------------------

void boards_plugin::stop_listening(const std::string& why)
{
    {
        const std::scoped_lock lock(mutex_);
        listening_ = false;
        status_ = why;
    }
    publish();
}

void boards_plugin::follow_log()
{
    listed_device device;
    std::uint32_t baud = 0;
    bool take_over = false;
    {
        const std::scoped_lock lock(mutex_);
        const listed_device* const now = chosen();
        if (listening_ && now != nullptr)
            device = *now;
        baud = static_cast<std::uint32_t>(log_baud_);
        take_over = take_over_;
    }
    if (device.path.empty())
    {
        // Not wanted, or the board is away for now.
        close_port();
        const std::scoped_lock lock(mutex_);
        next_try_ = clock_type::now() + 500ms;
        return;
    }
    if (port_ == nullptr || identity_of(port_device_) != identity_of(device))
    {
        {
            const std::scoped_lock lock(mutex_);
            if (clock_type::now() < next_try_)
                return;
            next_try_ = clock_type::now() + 1s;
        }
        if (!device.held_by.empty() && !take_over)
        {
            stop_listening("The port \"" + device.held_by +
                           "\" uses this board. Turn on \"Stop the port that "
                           "uses it\" to read its log here.");
            return;
        }
        try
        {
            open_port(device, baud, take_over);
        }
        catch (const host_error& error)
        {
            say("The log waits for the board: " + std::string(error.what()));
            return;
        }
        say("Reading the log of " + device.path + " at " +
            std::to_string(baud) + " baud.");
        return;
    }
    if (port_baud_ != baud)
    {
        // After a job the line says what came of that.
        const bool after_job = port_baud_ == 0;
        port_->set_speed(baud);
        port_baud_ = baud;
        if (!after_job)
            say("Reading the log of " + port_->path() + " at " +
                std::to_string(baud) + " baud.");
    }

    std::array<std::uint8_t, 4096> bytes{};
    try
    {
        const std::size_t size = port_->read(bytes.data(), bytes.size(), 100ms);
        if (size == 0)
        {
            publish();
            return;
        }
        {
            const std::scoped_lock lock(mutex_);
            log_.add(bytes.data(), size);
        }
        publish();
    }
    catch (const device_lost& error)
    {
        // It is opened again when it is back.
        close_port();
        mark(error.what());
        say("The log waits for the board: " + std::string(error.what()) + ".");
        const std::scoped_lock lock(mutex_);
        next_refresh_ = {};
        next_try_ = clock_type::now() + 500ms;
    }
}

void boards_plugin::save_log(const std::string& path)
{
    std::vector<std::uint8_t> bytes;
    {
        const std::scoped_lock lock(mutex_);
        bytes = log_.bytes();
    }
    if (bytes.empty())
        return say("The log is empty.");
    file_open_message open;
    open.path = path;
    open.access = file_access::write;
    const std::uint64_t file =
        link_.ask_for<file_opened_message>(open, waiting()).file;
    for (std::size_t done = 0; done < bytes.size();)
    {
        const std::size_t part = std::min(bytes.size() - done, max_file_part);
        file_write_message body;
        body.file = file;
        const auto from = bytes.begin() + static_cast<std::ptrdiff_t>(done);
        body.data.assign(from, from + static_cast<std::ptrdiff_t>(part));
        link_.ask(body, waiting());
        done += part;
    }
    file_close_message close;
    close.file = file;
    link_.ask(close, waiting());
    say("Saved the log in " + file_name(path) + ".");
}

// -- jobs --------------------------------------------------------------------

void boards_plugin::run(const job& what)
{
    std::string result;
    std::string note;
    bool done = false;
    try
    {
        result = perform(what);
        done = true;
    }
    catch (const stopped&)
    {
        result = "Stopped.";
        if (what.kind == job_kind::write || what.kind == job_kind::restore ||
            what.kind == job_kind::erase)
            result += " The program in the board may be incomplete: write it "
                      "again.";
    }
    catch (const flasher::flash_error& error)
    {
        result = explain(error, what);
    }
    catch (const device_lost& error)
    {
        result = "The connection ended: " + std::string(error.what()) + ".";
    }
    catch (const std::exception& error)
    {
        result = error.what();
    }
    if (ending_)
        return;
    stop_ = false;
    bool listening = false;
    {
        const std::scoped_lock lock(mutex_);
        listening = listening_;
        next_try_ = {};
    }
    if (!done && port_ != nullptr && what.family == flasher::family::esp &&
        what.reset == flasher::reset_kind::lines)
    {
        // The chip can still be in its start-up program, at any speed.  A
        // press of its reset line starts what is in its flash memory.
        try
        {
            port_->set_lines(press_reset);
        }
        catch (const std::exception&)
        {
            note = " Press RESET on the board.";
        }
    }
    mark(fitting(result, max_panel_status));
    if (!listening)
        close_port();
    else if (port_ != nullptr)
        port_baud_ = 0; // whatever it is now, the log sets it again
    {
        const std::scoped_lock lock(mutex_);
        busy_ = false;
        waiting_for_person_ = false;
        progress_.reset();
        status_ = result + note;
        next_refresh_ = {};
    }
    publish();
}

flasher::progress boards_plugin::progress(std::string text,
                                          std::uint64_t before,
                                          std::uint64_t total)
{
    return [this, text = std::move(text), before, total](std::uint32_t done,
                                                         std::uint32_t)
    {
        check_stop();
        {
            const std::scoped_lock lock(mutex_);
            const double part = total == 0
                                    ? 0.0
                                    : static_cast<double>(before + done) /
                                          static_cast<double>(total);
            progress_ = std::clamp(part, 0.0, 1.0);
            status_ = text;
        }
        publish();
    };
}

std::vector<std::uint8_t> boards_plugin::read_file(const std::string& path)
{
    file_open_message open;
    open.path = path;
    const auto opened = link_.ask_for<file_opened_message>(open, waiting());
    std::vector<std::uint8_t> out;
    while (out.size() < opened.size)
    {
        file_read_message body;
        body.file = opened.file;
        body.offset = out.size();
        body.size = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(opened.size - out.size(), max_file_part));
        const auto part =
            link_.ask_for<file_data_message>(body, waiting()).data;
        if (part.empty())
            break;
        out.insert(out.end(), part.begin(), part.end());
    }
    file_close_message close;
    close.file = opened.file;
    link_.ask(close, waiting());
    if (out.empty() || out.size() != opened.size)
        throw not_possible("The file " + file_name(path) +
                           (out.empty() ? " is empty." : " can't be read."));
    return out;
}

std::string boards_plugin::perform(const job& what)
{
    std::vector<std::uint8_t> image;
    if (what.kind == job_kind::write || what.kind == job_kind::restore)
    {
        image = read_file(what.file);
        // Before the board is touched.
        if (what.kind == job_kind::restore &&
            image.size() != what.expected->flash_size)
            throw not_possible("This is not a backup of this board: it has " +
                               size_text(image.size()) +
                               ", and the flash memory has " +
                               size_text(what.expected->flash_size) + ".");
    }

    const bool held = !what.device.held_by.empty() && port_ == nullptr;
    if (held && !what.take_over)
        throw not_possible("The port \"" + what.device.held_by +
                           "\" uses this board. Turn on \"Stop the port that "
                           "uses it\", then try again.");
    if (port_ == nullptr ||
        identity_of(port_device_) != identity_of(what.device))
        open_port(what.device, start_baud, what.take_over);
    device_port& port = *port_;
    if (what.kind == job_kind::restart &&
        what.reset == flasher::reset_kind::lines)
    {
        std::uint32_t baud = 0;
        {
            const std::scoped_lock lock(mutex_);
            baud = static_cast<std::uint32_t>(log_baud_);
        }
        port.set_speed(baud);
        port.set_lines(press_reset);
        return "Restarted the board.";
    }
    port.may_vanish(what.reset == flasher::reset_kind::usb_inside);
    port.set_speed(start_baud);

    flasher::connect_options how;
    how.kind = what.family;
    how.reset = what.reset;
    const bool by_hand = what.reset == flasher::reset_kind::by_hand;
    how.timeout = by_hand ? 0ms : 10s;
    {
        const std::scoped_lock lock(mutex_);
        waiting_for_person_ = by_hand;
    }
    say(by_hand ? what_to_do_by_hand(what.family)
                : std::string("Connecting to the board."));
    const auto board = flasher::board::connect(port, how);
    const flasher::board_info info = board->info();
    {
        const std::scoped_lock lock(mutex_);
        waiting_for_person_ = false;
        known_board known;
        known.chip = info.chip;
        known.mac = info.mac ? flasher::mac_text(*info.mac) : std::string();
        known.flash = size_text(info.flash_size);
        names_.identified(identity_of(what.device), known);
        identified_[identity_of(what.device)] = info;
    }
    publish();

    std::string result;
    const bool changes = what.kind == job_kind::write ||
                         what.kind == job_kind::restore ||
                         what.kind == job_kind::erase;
    if (changes && !same_board(*what.expected, info))
        result = "Nothing was written: this is another board than the one "
                 "that was identified here. Look at it, then try again.";
    else
    {
        if (what.speed > start_baud && what.kind != job_kind::identify &&
            what.kind != job_kind::restart &&
            what.reset != flasher::reset_kind::usb_inside)
            raise_speed(*board, what.speed);
        switch (what.kind)
        {
        case job_kind::identify:
            result = "Found a " + info.chip + " with " +
                     size_text(info.flash_size) + " of flash memory.";
            break;
        case job_kind::restart:
            result = "Restarted the " + info.chip + ".";
            break;
        case job_kind::back_up:
            result = do_back_up(what, *board);
            break;
        case job_kind::write:
        case job_kind::restore:
            result = do_write(what, *board, image);
            break;
        case job_kind::erase:
            board->erase_all(progress("Erasing the flash memory.", 0,
                                      info.flash_size - info.write_from));
            result = "Erased the flash memory of the " + info.chip + ".";
            break;
        }
    }

    std::uint32_t baud = 0;
    {
        const std::scoped_lock lock(mutex_);
        baud = static_cast<std::uint32_t>(log_baud_);
        progress_.reset();
    }
    // What the chip prints first comes after the line that says what was
    // done, so `run` marks it after this; the log is read only after that.
    if (!board->restart(baud))
        result += " Take the power off the board and give it back to start "
                  "its program.";
    return result;
}

void boards_plugin::drop_file(const file_close_message& close) noexcept
{
    try
    {
        link_.ask(close, waiting());
    }
    catch (const std::exception&)
    {
        // Studio drops it itself when the plugin ends.
        return;
    }
}

std::string boards_plugin::do_back_up(const job& what, flasher::board& board)
{
    const std::uint32_t size = board.info().flash_size;
    file_open_message open;
    open.path = what.file;
    open.access = file_access::write;
    const std::uint64_t file =
        link_.ask_for<file_opened_message>(open, waiting()).file;
    file_close_message close;
    close.file = file;
    close.commit = false;
    const auto began = clock_type::now();
    try
    {
        for (std::uint32_t done = 0; done < size;)
        {
            const std::uint32_t part = std::min(size - done, backup_part);
            const auto bytes = board.read(
                done, part,
                progress("Reading the flash memory (" + size_text(size) + ").",
                         done, size));
            file_write_message body;
            body.file = file;
            body.data.assign(bytes.begin(), bytes.end());
            link_.ask(body, waiting());
            done += part;
        }
        close.commit = true;
        link_.ask(close, waiting());
    }
    catch (...)
    {
        // The file that was there before stays as it was.
        if (!close.commit)
            drop_file(close);
        throw;
    }
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
                             clock_type::now() - began)
                             .count();
    return "Saved all " + size_text(size) + " of the " + board.info().chip +
           " in " + file_name(what.file) + " (" + std::to_string(seconds) +
           " s). It can hold the password of your Wi-Fi.";
}

std::string boards_plugin::do_write(const job& what, flasher::board& board,
                                    const std::vector<std::uint8_t>& image)
{
    const flasher::board_info& info = board.info();
    std::uint32_t at = what.address;
    std::vector<std::uint8_t> bytes = image;
    if (what.kind == job_kind::restore)
    {
        // The part that is never written is in the backup too.
        at = info.write_from;
        bytes.erase(bytes.begin(),
                    bytes.begin() + static_cast<std::ptrdiff_t>(at));
    }
    board.write(at, bytes,
                progress("Writing " + file_name(what.file) + " (" +
                             size_text(bytes.size()) + ").",
                         0, bytes.size()));
    return (what.kind == job_kind::restore ? "Restored " : "Wrote ") +
           file_name(what.file) + " to the " + info.chip + " at " +
           hex_text(at) + " and checked it.";
}

// -- the panel ---------------------------------------------------------------

void boards_plugin::publish()
{
    const std::scoped_lock lock(mutex_);
    dirty_ = true;
    changed_.notify_all();
}

void boards_plugin::show()
{
    const auto now = clock_type::now();
    if (!dirty_ || now < next_publish_)
        return;
    next_publish_ = now + view_pause;
    panel_state_message body;
    {
        const std::scoped_lock lock(mutex_);
        dirty_ = false;
        if (!panel_open_)
            return;
        body.panel = panel_id;
        body.view = to_json(view());
    }
    static_cast<void>(link_.tell(body));
}

panel_view boards_plugin::view() const
{
    const listed_device* const device = chosen();
    const bool ready = device != nullptr && !busy_;
    const flasher::board_info* info = nullptr;
    if (device != nullptr)
        if (const auto found = identified_.find(identity_of(*device));
            found != identified_.end())
            info = &found->second;
    const bool writable = ready && info != nullptr && !info->secured;
    const std::string chip = info == nullptr ? "board" : info->chip;

    panel_view out;
    out.status = fitting(status_, max_panel_status);
    if (busy_)
        out.badge = waiting_for_person_ ? "waiting for you" : "busy";
    out.progress = progress_;

    const auto control = [&](const char* id, const char* label,
                             const char* group, panel_control_type type,
                             panel_control_value value,
                             const char* help) -> panel_control&
    {
        panel_control each;
        each.id = id;
        each.label = label;
        each.group = group;
        each.type = type;
        each.value = std::move(value);
        each.enabled = !busy_;
        each.help = help;
        out.controls.push_back(std::move(each));
        return out.controls.back();
    };
    const auto action = [&](const char* id, const char* label,
                            const char* group, bool enabled) -> panel_action&
    {
        panel_action each;
        each.id = id;
        each.label = label;
        each.group = group;
        each.enabled = enabled;
        out.actions.push_back(std::move(each));
        return out.actions.back();
    };
    const auto asks = [](panel_action& which, panel_ask_type type,
                         const char* label, path_access access,
                         std::string value = {})
    {
        panel_ask ask;
        ask.type = type;
        ask.label = label;
        ask.access = access;
        ask.value = std::move(value);
        which.ask = std::move(ask);
    };

    // The boards.
    constexpr const char* boards_group = "Board";
    panel_list list;
    list.id = "devices";
    list.label = "Serial devices";
    list.columns = {{"path", "Device"},
                    {"name", "Name"},
                    {"board", "Board"},
                    {"used", "Used by"}};
    list.empty = "No serial device is connected.";
    for (const listed_device& each : devices_)
    {
        if (list.rows.size() == max_panel_rows)
            break;
        const known_board known = names_.at(identity_of(each));
        std::string board = known.chip;
        if (!known.mac.empty())
            board += " " + known.mac;
        if (board.empty())
            board = each.description;
        const bool mine = holding_ == each.path;
        list.rows.push_back({each.path,
                             {fitting(each.path, max_panel_cell),
                              fitting(known.name, max_panel_cell),
                              fitting(board, max_panel_cell),
                              mine ? std::string("This panel")
                                   : fitting(each.held_by, max_panel_cell)},
                             false});
    }
    list.selected = device == nullptr ? std::string() : device->path;
    out.lists.push_back(std::move(list));

    control("family", "Kind of chip", boards_group, panel_control_type::choice,
            family_, "")
        .options = {{"esp", "Espressif (ESP32, ESP8266)"},
                    {"beken", "Beken (BK7231N, BK7231T)"}};
    control("reset", "Restart the chip", boards_group,
            panel_control_type::choice, reset_,
            "How the chip gets ready to be read and written. By itself: "
            "through the lines of the USB adapter or the chip's own USB port. "
            "By hand: the panel says what to do and waits.")
        .options = {{"auto", "As this board usually needs it"},
                    {"lines", "Through DTR and RTS"},
                    {"usb", "Through the chip's own USB port"},
                    {"hand", "By hand"}};
    control("speed", "Speed for reading and writing", boards_group,
            panel_control_type::choice, speed_,
            "Choose a lower one when a long or loose cable gives errors.")
        .options = {{"115200", "115200 baud"},
                    {"230400", "230400 baud"},
                    {"460800", "460800 baud"},
                    {"921600", "921600 baud"}};
    control("take_over", "Stop the port that uses it", boards_group,
            panel_control_type::boolean, take_over_,
            "When a port of Studio uses the board, stop that port for as long "
            "as needed and start it again afterwards.");
    action("identify", "Identify", boards_group, ready).role =
        info == nullptr ? panel_action_role::primary
                        : panel_action_role::standard;
    const bool by_hand =
        reset_ == "hand" || (reset_ == "auto" && family_ == "beken");
    action("restart", "Restart", boards_group, ready && !by_hand);
    {
        panel_action& name = action("name", "Name...", boards_group, !busy_);
        name.row_list = "devices";
        asks(name, panel_ask_type::text, "Name of this board",
             path_access::read,
             device == nullptr ? std::string()
                               : names_.at(identity_of(*device)).name);
    }
    action("refresh", "Look again", boards_group, !busy_).role =
        panel_action_role::quiet;

    // The flash memory.
    constexpr const char* flash_group = "Flash memory";
    asks(action("back_up", "Back up...", flash_group, ready),
         panel_ask_type::path, "Save the whole flash memory in",
         path_access::write);
    {
        panel_action& restore =
            action("restore", "Restore...", flash_group, writable);
        restore.role = panel_action_role::danger;
        restore.confirm =
            fitting("Replace everything in the flash memory of the " + chip +
                        " with a backup?",
                    max_panel_sentence);
        asks(restore, panel_ask_type::path, "Backup to restore",
             path_access::read);
    }
    {
        panel_action& erase =
            action("erase", "Erase everything", flash_group, writable);
        erase.role = panel_action_role::danger;
        erase.confirm = fitting("Erase the whole flash memory of the " + chip +
                                    "? Its program and settings are lost.",
                                max_panel_sentence);
    }
    control("image", "Program to write", flash_group, panel_control_type::path,
            image_,
            "A .bin file. For an ESP32, a file that holds the whole image "
            "goes at 0x0, and a program alone usually at 0x10000. For a "
            "BK7231, a program for updates goes at 0x11000.");
    control("address", "Write at address", flash_group,
            panel_control_type::text, address_,
            "The start of a sector: a multiple of 0x1000.")
        .max_length = 16;
    {
        panel_action& write =
            action("write", "Write", flash_group,
                   writable && !image_.empty() && !address_.empty());
        write.role = panel_action_role::danger;
        write.confirm =
            fitting("Write " + file_name(image_) + " at " + address_ +
                        " of the " + chip + "? What is there is replaced.",
                    max_panel_sentence);
    }
    action("stop", "Stop", flash_group, busy_);

    // The card beside the list.
    panel_note about;
    about.id = "about";
    about.finding = true;
    if (device == nullptr)
    {
        about.label = "No board is chosen";
        about.text = "Choose a device in the list.";
    }
    else if (info == nullptr)
    {
        about.label = "Press Identify to see which board this is";
        about.text = "That restarts the board and writes nothing. Writing is "
                     "possible after it.";
    }
    else
    {
        about.label = info->chip + ", " + size_text(info->flash_size) +
                      " of flash memory";
        if (info->mac)
            about.text = "MAC address " + flasher::mac_text(*info->mac) + ".\n";
        if (info->secured)
            about.text += "Flash encryption or secure boot is on, so this "
                          "panel does not write to it.\n";
        if (info->write_from != 0)
            about.text += "The first " + size_text(info->write_from) +
                          " hold its start-up program and are never "
                          "written.\n";
        if (!info->boot_known)
            about.text += "This plugin has not seen this version of its "
                          "start-up program before.\n";
    }
    out.notes.push_back(std::move(about));

    // The log.
    constexpr const char* log_group = "Log of the board";
    control("listen", "Read the log", log_group, panel_control_type::boolean,
            listening_,
            "Shows what the board prints, before and after it is written. The "
            "panel uses the device for as long as this is on.")
        .enabled = true;
    {
        panel_control& baud =
            control("log_baud", "Speed of the log", log_group,
                    panel_control_type::integer, log_baud_, "");
        baud.enabled = true;
        baud.min = 300;
        baud.max = 4000000;
        baud.unit = "baud";
    }
    control("log_hex", "Show bytes", log_group, panel_control_type::boolean,
            log_hex_, "")
        .enabled = true;
    asks(action("save_log", "Save the log...", log_group,
                !busy_ && !log_.empty()),
         panel_ask_type::path, "Save the log in", path_access::write);
    action("clear_log", "Clear", log_group, !log_.empty()).role =
        panel_action_role::quiet;
    panel_note log;
    log.id = "log";
    log.label = "Log";
    log.group = log_group;
    log.mono = true;
    log.text = log_hex_ ? log_.hex(log_shown) : log_.text(log_shown);
    out.notes.push_back(std::move(log));
    return out;
}

} // namespace boards
