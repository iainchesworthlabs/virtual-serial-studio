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
#include <limits>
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
/// The vendor of a USB port inside a chip of Espressif.
constexpr std::uint32_t espressif = 0x303A;
constexpr std::uint32_t start_baud = 115200;
/// Studio drops what comes faster than a few views in a second.
constexpr std::chrono::milliseconds view_pause{300};
constexpr std::size_t log_lines = 24;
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

/// The label of the card, which has room for one short procedure.
std::string what_to_do_by_hand(std::optional<flasher::family> family)
{
    if (!family)
        return "Start the chip again manually";
    if (*family == flasher::family::beken)
        return "Disconnect the power of the board. Wait 1 second. Then connect "
               "the power again.";
    return "Hold BOOT on the board. Push and release RESET. Then release BOOT.";
}

/// What stands under it.
std::string why_by_hand(std::optional<flasher::family> family)
{
    const std::string cen = "As an alternative, connect CEN to ground for 1 "
                            "second.";
    if (!family)
        return "The adapter cannot reset this chip.\nESP32 or ESP8266: Hold "
               "BOOT. Push and release RESET. Then release BOOT.\nBeken: "
               "Disconnect the power of the board. Wait 1 second. Then connect "
               "the power again. " +
               cen;
    if (*family == flasher::family::beken)
        return "The chip responds only immediately after it starts. Keep the "
               "adapter connected to the computer.\n" +
               cen;
    return "The chip then starts its start-up program.";
}

/// What to look at when a chip stays silent, the likeliest first.
std::string what_to_check(std::optional<flasher::family> family)
{
    const std::string beken_pins =
        "On a Beken module, TX is TX1 (P11) and RX is RX1 (P10). On a CB3S, "
        "TX1 "
        "is pin 16, RX1 is pin 15 and ground is pin 9.";
    const std::string wires =
        "2. TX of the board must connect to RX of the adapter. RX of the board "
        "must connect to TX of the adapter.\n"
        "3. The board, the adapter and the power supply must have the same "
        "ground.\n";
    if (family == flasher::family::beken)
        return "Examine these items in this sequence:\n"
               "1. The module must have 3.3 V at its power pins. Many adapters "
               "cannot supply enough current.\n" +
               wires + "Hold all the contacts tightly while the chip starts. " +
               beken_pins;
    return "Examine these items in this sequence:\n"
           "1. The board must have power. The USB cable must also have data "
           "wires.\n" +
           wires +
           (family ? "4. GPIO0 (BOOT) must be connected to ground while the "
                     "chip starts."
                   : "4. On an ESP32, GPIO0 (BOOT) must be connected to ground "
                     "while the chip starts.\n" +
                         beken_pins);
}

/// Why a file must not go to the board that was identified, or empty.
std::string file_trouble(const std::optional<flasher::file_facts>& file,
                         const flasher::board_info* board)
{
    if (!file)
        return {};
    if (board != nullptr)
    {
        if (file->address && *file->address < board->write_from)
            return "This file replaces the start-up program of the " +
                   board->chip +
                   ". The plugin does not write that part. Select the file "
                   "that contains only the program. Its name frequently "
                   "contains _UA_.";
        return flasher::why_not(*file, *board);
    }
    return file->kind == flasher::file_kind::not_raw ||
                   file->kind == flasher::file_kind::update_package
               ? file->text
               : std::string();
}

/// The start of what is said when a job ended before it changed the board.
const std::string nothing_written = "The plugin did not write to the board.";

std::string in_use(const listed_device& device)
{
    return "The port \"" + fitting(device.held_by, 60) +
           "\" uses this board. Set \"Stop the port that uses the board\" to "
           "on. Then try again.";
}

/// Leaves the chip in its start-up program, at the speed that a job starts
/// with.
bool stays_ready(flasher::board& board, bool was_faster)
{
    try
    {
        if (was_faster)
            board.set_speed(start_baud);
        return true;
    }
    catch (const flasher::flash_error&)
    {
        return false;
    }
}

/// The last lines of a text.  The note of a panel does not scroll by itself,
/// so a long one would hide what came last.
std::string last_lines(std::string text, std::size_t most)
{
    std::size_t at = text.size();
    if (at != 0 && text.back() == '\n')
        --at;
    for (std::size_t lines = 0; lines < most; ++lines)
    {
        at = at == 0 ? std::string::npos : text.rfind('\n', at - 1);
        if (at == std::string::npos)
            return text;
    }
    return text.substr(at + 1);
}

} // namespace

// -- start and end -----------------------------------------------------------

boards_plugin::boards_plugin(host_link::send_function send,
                             std::chrono::milliseconds help_after)
    : help_after_(help_after), link_(std::move(send))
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
            use_default_address();
            failed_ = false;
            status_.clear();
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
    if (item == "family" && one_of({"auto", "esp", "beken"}))
    {
        family_ = value;
        failed_ = false;
        use_default_address();
    }
    else if (item == "reset" && one_of({"auto", "lines", "usb", "hand"}))
        reset_ = value;
    else if (item == "speed" &&
             one_of({"115200", "230400", "460800", "921600"}))
        speed_ = value;
    else if (item == "take_over")
        take_over_ = value == "true";
    else if (item == "image")
    {
        image_ = value;
        file_.reset();
        file_problem_.clear();
        address_chosen_ = false;
        if (!value.empty())
            queue_.push_back([this, value] { look_at(value); });
    }
    else if (item == "address")
    {
        address_ = value;
        address_chosen_ = true;
    }
    else if (item == "listen")
    {
        listening_ = value == "true";
        next_try_ = {};
        // A log that can't start says so itself.
        if (!busy_)
            status_ =
                listening_ ? "The plugin opens the log." : "The log stopped.";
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

void boards_plugin::use_default_address()
{
    // Unless the user or the file said it.
    if (address_chosen_ || (file_ && file_->address))
        return;
    const flasher::board_info* info = nullptr;
    if (const auto* const device = chosen())
        if (const auto found = identified_.find(identity_of(*device));
            found != identified_.end())
            info = &found->second;
    address_ = is_beken(info) ? "0x11000" : "0x0";
}

bool boards_plugin::is_beken(const flasher::board_info* info) const
{
    return info != nullptr ? info->kind == flasher::family::beken
                           : family_ == "beken";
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
    else if (item == "test_adapter")
        begin(job_kind::test_adapter);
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
    if (family_ != "auto")
        what.family =
            family_ == "beken" ? flasher::family::beken : flasher::family::esp;
    const bool usb_inside = what.family != flasher::family::beken &&
                            device->vid == espressif && device->pid == 0x1001U;
    what.usb_inside = reset_ == "usb" || (reset_ == "auto" && usb_inside);
    what.lines = reset_ == "auto" || reset_ == "lines";
    what.person = reset_ == "auto" || reset_ == "hand";
    what.take_over = take_over_;
    std::from_chars(speed_.data(), speed_.data() + speed_.size(), what.speed);
    if (const auto known = identified_.find(identity_of(*device));
        known != identified_.end())
        what.expected = known->second;
    if (kind != job_kind::identify && kind != job_kind::restart &&
        kind != job_kind::back_up && kind != job_kind::test_adapter &&
        !what.expected)
        return;
    if (kind == job_kind::write)
    {
        // A UF2 file brings its own.
        const bool own = file_ && file_->kind == flasher::file_kind::uf2;
        const auto address = own ? 0U : address_of(address_);
        if (!address || file.empty())
        {
            status_ =
                file.empty()
                    ? "Select a program to write first."
                    : "The address must be a number, for example 0x10000.";
            return;
        }
        what.address = *address;
    }
    if ((kind == job_kind::back_up || kind == job_kind::restore) &&
        file.empty())
        return;
    busy_ = true;
    failed_ = false;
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
        // One device leaves nothing to select.
        if (selected_.empty() && devices_.size() == 1)
            selected_ = devices_.front().path;
        // A chip that was away starts its program when it is back.
        std::erase_if(reached_,
                      [&](const auto& each)
                      {
                          return std::ranges::find(devices_, each.first,
                                                   identity_of) ==
                                 devices_.end();
                      });
    }
    publish();
}

const listed_device* boards_plugin::chosen() const
{
    const auto found =
        std::ranges::find(devices_, selected_, &listed_device::path);
    return found == devices_.end() ? nullptr : &*found;
}

void boards_plugin::help_waiting()
{
    const auto port = port_;
    const bool heard = port != nullptr && port->received() != heard_before_;
    const std::scoped_lock lock(mutex_);
    if (!waiting_for_person_ ||
        clock_type::now() < waiting_since_ + help_after_ ||
        (waiting_long_ && heard_ == heard))
        return;
    waiting_long_ = true;
    heard_ = heard;
    dirty_ = true;
}

void boards_plugin::check_stop()
{
    help_waiting();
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
            stop_listening(in_use(device));
            return;
        }
        try
        {
            open_port(device, baud, take_over);
        }
        catch (const host_error& error)
        {
            say("The plugin cannot open the log. It tries again each second. " +
                std::string(error.what()));
            return;
        }
        say("The log shows " + device.path + " at " + std::to_string(baud) +
            " baud.");
        return;
    }
    if (port_baud_ != baud)
    {
        // After a job the line says what came of that.
        const bool after_job = port_baud_ == 0;
        port_->set_speed(baud);
        port_baud_ = baud;
        if (!after_job)
            say("The log shows " + port_->path() + " at " +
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
        say(std::string(error.what()) +
            " The log continues when the board is connected again.");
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
    say("The plugin saved the log in " + file_name(path) + ".");
}

// -- jobs --------------------------------------------------------------------

void boards_plugin::run(const job& what)
{
    std::string result;
    std::string note;
    std::string trouble;
    bool done = false;
    bool was_stopped = false;
    try
    {
        result = perform(what);
        done = true;
        if (what.kind == job_kind::back_up)
            note = " The backup can contain your Wi-Fi password.";
        else if (what.kind == job_kind::write || what.kind == job_kind::restore)
        {
            const std::scoped_lock lock(mutex_);
            if (!listening_)
                note = " To see its output, set \"Read the log\" to on.";
        }
    }
    catch (const stopped&)
    {
        was_stopped = true;
        result = "You stopped the job.";
        if (what.kind == job_kind::write || what.kind == job_kind::restore ||
            what.kind == job_kind::erase)
            result += " It is possible that the program in the board is "
                      "damaged. Write it again.";
    }
    catch (const flasher::flash_error& error)
    {
        result = error.what();
        if (error.code() == flasher::problem::no_answer)
        {
            result = "The chip did not respond.";
            trouble = what_to_check(what.family);
            if (what.family || !what.person)
                trouble += "\nIf this does not help, set \"Type of chip\" and "
                           "\"Chip reset\" to Automatic.";
        }
    }
    catch (const device_lost& error)
    {
        result = error.what();
        const std::scoped_lock lock(mutex_);
        reached_.erase(identity_of(what.device));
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
    if (!done && port_ != nullptr && what.lines && !what.usb_inside)
    {
        // The chip can still be in its start-up program, at any speed.  A
        // press of its reset line starts what is in its flash memory.
        try
        {
            port_->set_lines(press_reset);
        }
        catch (const std::exception&)
        {
            note = " Push RESET on the board.";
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
        failed_ =
            !was_stopped && (!done || result.starts_with(nothing_written));
        trouble_ = trouble;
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

std::pair<std::vector<std::uint8_t>, std::uint64_t>
boards_plugin::read_start(const std::string& path, std::uint64_t most)
{
    file_open_message open;
    open.path = path;
    const auto opened = link_.ask_for<file_opened_message>(open, waiting());
    const std::uint64_t wanted = std::min(opened.size, most);
    std::vector<std::uint8_t> out;
    while (out.size() < wanted)
    {
        file_read_message body;
        body.file = opened.file;
        body.offset = out.size();
        body.size = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(wanted - out.size(), max_file_part));
        const auto part =
            link_.ask_for<file_data_message>(body, waiting()).data;
        if (part.empty())
            break;
        out.insert(out.end(), part.begin(), part.end());
    }
    file_close_message close;
    close.file = opened.file;
    link_.ask(close, waiting());
    if (out.empty() || out.size() != wanted)
        throw not_possible("The file " + file_name(path) +
                           (out.empty() ? " is empty." : " cannot be read."));
    return {std::move(out), opened.size};
}

std::vector<std::uint8_t> boards_plugin::read_file(const std::string& path)
{
    return read_start(path, std::numeric_limits<std::uint64_t>::max()).first;
}

void boards_plugin::look_at(const std::string& path)
{
    flasher::file_facts facts;
    std::string problem;
    try
    {
        const auto [start, size] = read_start(path, flasher::file_start_size);
        facts = flasher::look_at_file(start, size, file_name(path));
    }
    catch (const stopped&)
    {
        throw;
    }
    catch (const std::exception& error)
    {
        problem = error.what();
    }
    {
        const std::scoped_lock lock(mutex_);
        if (image_ != path)
            return;
        if (problem.empty())
            file_ = facts;
        file_problem_ = problem;
        if (facts.address && !address_chosen_)
            address_ = hex_text(*facts.address);
    }
    publish();
}

std::string boards_plugin::do_test_adapter(const job& what)
{
    device_port& port = *port_;
    std::vector<std::uint8_t> sent(256);
    for (std::size_t each = 0; each < sent.size(); ++each)
        sent[each] = static_cast<std::uint8_t>(each);
    for (const std::uint32_t speed : {start_baud, what.speed})
    {
        port.set_speed(speed);
        port.discard_input();
        port.write(sent.data(), sent.size());
        std::vector<std::uint8_t> back;
        std::array<std::uint8_t, 512> part{};
        const auto until = clock_type::now() + 1s;
        while (back.size() < sent.size() && clock_type::now() < until)
        {
            const std::size_t size = port.read(part.data(), part.size(), 100ms);
            back.insert(back.end(), part.begin(),
                        part.begin() + static_cast<std::ptrdiff_t>(size));
        }
        if (back.empty())
            throw not_possible(
                "The adapter received no data. If its TX and RX are connected "
                "together, the adapter, its cable or its driver is "
                "defective.");
        if (back != sent)
            throw not_possible("The adapter received incorrect data at " +
                               std::to_string(speed) +
                               " baud. Select a lower speed, or use a "
                               "different cable or adapter.");
    }
    return "The adapter operates correctly. Connect its wires to the board "
           "again.";
}

std::pair<flasher::connect_options, bool> boards_plugin::reach(const job& what)
{
    flasher::connect_options how;
    if (what.usb_inside)
    {
        how.reset = flasher::reset_kind::usb_inside;
        return {how, false};
    }
    heard_before_ = port_->received();
    flasher::find_options look;
    look.esp = what.family != flasher::family::beken;
    look.beken = what.family != flasher::family::esp;
    look.lines = what.lines;
    look.person = what.person;
    look.timeout = what.person ? 0ms : 10s;
    look.ask_person = [this]
    {
        {
            const std::scoped_lock lock(mutex_);
            waiting_for_person_ = true;
            waiting_since_ = clock_type::now();
            waiting_long_ = false;
        }
        say("The plugin waits until the chip starts.");
    };
    const auto found = flasher::find_chip(*port_, look);
    if (!found)
        throw flasher::flash_error(flasher::problem::no_answer,
                                   "The chip did not respond.");
    how.kind = found->kind;
    // A Beken chip that answered needs no second reset.
    how.reset = found->by_person || found->kind == flasher::family::beken
                    ? flasher::reset_kind::by_hand
                    : flasher::reset_kind::lines;
    return {how, found->by_person};
}

std::unique_ptr<flasher::board> boards_plugin::connect(const job& what,
                                                       bool& by_person)
{
    for (;;)
    {
        auto [how, person] = reach(what);
        by_person = person;
        // It answered a moment ago, so it needs no long wait.
        const bool can_wait_again =
            person && what.person && how.kind == flasher::family::beken;
        if (can_wait_again)
            how.timeout = 1s;
        try
        {
            return flasher::board::connect(*port_, how);
        }
        catch (const flasher::flash_error& error)
        {
            // A wire that a person holds to the reset pin touches it more than
            // once, so the chip can answer and then start again.
            if (!can_wait_again || error.code() != flasher::problem::no_answer)
                throw;
        }
    }
}

std::string boards_plugin::perform(const job& what)
{
    // Before the board is touched.
    const auto parts =
        what.kind == job_kind::write || what.kind == job_kind::restore
            ? parts_of(what)
            : std::vector<flasher::file_part>();

    const bool held = !what.device.held_by.empty() && port_ == nullptr;
    if (held && !what.take_over)
        throw not_possible(in_use(what.device));
    if (port_ == nullptr ||
        identity_of(port_device_) != identity_of(what.device))
        open_port(what.device, start_baud, what.take_over);
    device_port& port = *port_;
    if (what.kind == job_kind::test_adapter)
    {
        say("The plugin does a test of the adapter.");
        return do_test_adapter(what);
    }
    bool waits = false;
    {
        const std::scoped_lock lock(mutex_);
        const auto reached = reached_.find(identity_of(what.device));
        waits = reached != reached_.end() && reached->second.waits;
    }
    if (what.kind == job_kind::restart && !what.usb_inside && !waits)
    {
        std::uint32_t baud = 0;
        {
            const std::scoped_lock lock(mutex_);
            baud = static_cast<std::uint32_t>(log_baud_);
        }
        port.set_speed(baud);
        port.set_lines(press_reset);
        return "The plugin reset the board.";
    }
    port.may_vanish(what.usb_inside);
    port.set_speed(start_baud);

    say("The plugin connects to the board.");
    bool by_person = false;
    const auto board = connect(what, by_person);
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
        reached_[identity_of(what.device)] = {by_person, false};
        use_default_address();
    }
    publish();

    std::string result;
    const bool changes = what.kind == job_kind::write ||
                         what.kind == job_kind::restore ||
                         what.kind == job_kind::erase;
    if (changes && !same_board(*what.expected, info))
        result = nothing_written +
                 " This is not the board that you identified. Make sure that "
                 "the correct board is connected. Then try again.";
    else
    {
        const bool faster = what.speed > start_baud &&
                            what.kind != job_kind::identify &&
                            what.kind != job_kind::restart && !what.usb_inside;
        if (faster)
            raise_speed(*board, what.speed);
        switch (what.kind)
        {
        case job_kind::identify:
            result = "The board has a " + info.chip + " with " +
                     size_text(info.flash_size) + " of flash memory.";
            break;
        case job_kind::test_adapter: // needs no chip, and is done by now
            break;
        case job_kind::restart:
            result = "The " + info.chip + " started its program.";
            break;
        case job_kind::back_up:
        {
            result = do_back_up(what, *board);
            const std::scoped_lock lock(mutex_);
            backed_up_.insert(identity_of(what.device));
            break;
        }
        case job_kind::write:
        case job_kind::restore:
            result = do_write(what, *board, parts);
            break;
        case job_kind::erase:
            board->erase_all(progress("The plugin erases the flash memory.", 0,
                                      info.flash_size - info.write_from));
            result =
                "The plugin erased the flash memory of the " + info.chip + ".";
            break;
        }
        // A Beken chip that a person started stays in its start-up program,
        // so that the next job does not need the person again.
        if (by_person && info.kind == flasher::family::beken &&
            (what.kind == job_kind::identify ||
             what.kind == job_kind::back_up || what.kind == job_kind::erase) &&
            stays_ready(*board, faster))
        {
            const std::scoped_lock lock(mutex_);
            reached_[identity_of(what.device)].waits = true;
            progress_.reset();
            return result;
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
        result += " Push RESET on the board to start its program.";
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
            const auto bytes =
                board.read(done, part,
                           progress("The plugin reads the flash memory (" +
                                        size_text(size) + ").",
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
    return "The plugin made a backup of the " + board.info().chip + " in " +
           file_name(what.file) + " (" + size_text(size) + ", " +
           std::to_string(seconds) + " s).";
}

std::vector<flasher::file_part> boards_plugin::parts_of(const job& what)
{
    const flasher::board_info& board = *what.expected;
    std::vector<std::uint8_t> file = read_file(what.file);
    if (what.kind == job_kind::restore && file.size() != board.flash_size)
        throw not_possible(
            "This file is not a backup of this board. The file has " +
            size_text(file.size()) + ", but the flash memory has " +
            size_text(board.flash_size) + ".");
    const auto facts =
        flasher::look_at_file(file, file.size(), file_name(what.file));
    const std::string wrong = flasher::why_not(facts, board);
    if (!wrong.empty())
        throw not_possible(nothing_written + " " + wrong);

    std::vector<flasher::file_part> out;
    if (what.kind == job_kind::restore)
    {
        // The part that is never written is in the backup too.
        file.erase(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(
                                                    board.write_from));
        out.push_back({board.write_from, std::move(file)});
    }
    else if (facts.kind == flasher::file_kind::uf2)
    {
        flasher::uf2_parts all = flasher::unpack_uf2(file);
        if (!all.wrong.empty())
            throw not_possible(nothing_written + " " + all.wrong);
        // All of them, so that the first is not written for nothing.
        for (const flasher::file_part& each : all.parts)
            if (each.address < board.write_from ||
                std::uint64_t{each.address} + each.data.size() >
                    board.flash_size)
                throw not_possible(nothing_written +
                                   " A part of this file is for address " +
                                   hex_text(each.address) +
                                   ". The plugin cannot write that part on "
                                   "this board.");
        out = std::move(all.parts);
    }
    else
        out.push_back({what.address, std::move(file)});
    return out;
}

std::string
boards_plugin::do_write(const job& what, flasher::board& board,
                        const std::vector<flasher::file_part>& parts)
{
    std::uint64_t total = 0;
    for (const flasher::file_part& each : parts)
        total += each.data.size();
    const std::string name = file_name(what.file);
    std::uint64_t done = 0;
    std::string places;
    for (const flasher::file_part& each : parts)
    {
        board.write(each.address, each.data,
                    progress("The plugin writes " + name + " (" +
                                 size_text(total) + ").",
                             done, total));
        done += each.data.size();
        places += (places.empty() ? "" : ", ") + hex_text(each.address);
    }
    return (what.kind == job_kind::restore ? "The plugin restored "
                                           : "The plugin wrote ") +
           name + " to the " + board.info().chip + " at " + places +
           ". The data in the flash memory is correct.";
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

panel_note boards_plugin::card(const listed_device* device,
                               const flasher::board_info* info) const
{
    std::optional<flasher::family> family;
    if (family_ != "auto")
        family =
            family_ == "beken" ? flasher::family::beken : flasher::family::esp;
    else if (info != nullptr)
        family = info->kind;
    panel_note out;
    out.id = "about";
    out.finding = true;
    if (waiting_for_person_)
    {
        out.label = what_to_do_by_hand(family);
        if (!waiting_long_)
            out.text = why_by_hand(family);
        else
        {
            // Which of the two to do stays in view.
            out.text = family ? "The chip does not respond. Do the procedure "
                                "again.\n"
                              : why_by_hand(family) + "\n";
            out.text += heard_
                            ? "The adapter received some data. Thus, TX of the "
                              "board has a contact. Examine its RX first.\n"
                            : "The adapter received no data. Examine TX of the "
                              "board first.\n";
            out.text += what_to_check(family);
        }
        return out;
    }
    if (device == nullptr)
    {
        out.label = "Select a device in the list";
        out.text = "If your board is not in the list, connect it to the "
                   "computer.";
        return out;
    }
    if (failed_ && !trouble_.empty())
    {
        out.label = "The chip did not respond";
        out.text = trouble_;
        return out;
    }
    if (failed_)
    {
        // The status, which stands under it, has the reason.
        out.label = "The job did not complete";
        if (info != nullptr)
            out.text = info->chip + ", " + size_text(info->flash_size) +
                       " of flash memory.";
        return out;
    }
    if (info == nullptr)
    {
        out.label = "Click Identify to find the type of board";
        out.text = "The plugin resets the board and sends data to it. It does "
                   "not change the flash memory.";
        return out;
    }
    out.label =
        info->chip + ", " + size_text(info->flash_size) + " of flash memory";
    if (info->mac)
        out.text = "MAC address " + flasher::mac_text(*info->mac) + ".\n";
    if (info->secured)
        out.text +=
            "Flash encryption or secure boot is on. The plugin does not "
            "write to this chip.\n";
    if (info->write_from != 0)
        out.text += "The first " + size_text(info->write_from) +
                    " contain the start-up program. The plugin does not write "
                    "that part.\n";
    if (const auto reached = reached_.find(identity_of(*device));
        reached != reached_.end() && reached->second.waits)
        out.text += "The chip waits for the next job. Its own program does not "
                    "operate. To start it, click Start program.\n";
    if (!info->boot_known)
        out.text += "The plugin does not know this version of the start-up "
                    "program. Make a backup before you write.\n";
    return out;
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
        out.badge = waiting_for_person_ ? "action necessary" : "busy";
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
    constexpr const char* connection_group = "Connection";
    panel_list list;
    list.id = "devices";
    list.label = "Serial devices";
    list.columns = {{"path", "Device"},
                    {"name", "Name"},
                    {"board", "Board"},
                    {"used", "Used by"}};
    list.empty = "No serial device is connected to the computer.";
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
                             mine && waiting_for_person_});
    }
    list.selected = device == nullptr ? std::string() : device->path;
    out.lists.push_back(std::move(list));

    // What is done with the chosen board stands under the list.
    action("identify", "Identify", "", ready).role =
        info == nullptr ? panel_action_role::primary
                        : panel_action_role::standard;
    // Only when it does something: a chip that a person had to start is not
    // reset by the adapter, but one that waits can be told to start.
    const auto reached = device == nullptr
                             ? reached_.end()
                             : reached_.find(identity_of(*device));
    const bool waits = reached != reached_.end() && reached->second.waits;
    if (waits)
        action("restart", "Start program", "", ready);
    else if (reset_ != "hand" &&
             (reached == reached_.end() || !reached->second.by_person))
        action("restart", "Reset", "", ready);
    {
        panel_action& name = action("name", "Name...", "", !busy_);
        name.row_list = "devices";
        asks(name, panel_ask_type::text, "Name of this board",
             path_access::read,
             device == nullptr ? std::string()
                               : names_.at(identity_of(*device)).name);
    }
    action("stop", "Stop", "", busy_);
    action("refresh", "Find devices", "", !busy_).role =
        panel_action_role::quiet;
    out.notes.push_back(card(device, info));

    // How the board is reached.
    control("family", "Type of chip", connection_group,
            panel_control_type::choice, family_,
            "Automatic finds the type when you click Identify.")
        .options = {{"auto", "Automatic"},
                    {"esp", "Espressif (ESP32, ESP8266)"},
                    {"beken", "Beken (BK7231N, BK7231T)"}};
    control("reset", "Chip reset", connection_group, panel_control_type::choice,
            reset_,
            "Automatic uses the adapter first. If the chip does not respond, "
            "the panel tells you how to start the chip manually.")
        .options = {{"auto", "Automatic"},
                    {"lines", "With DTR and RTS"},
                    {"usb", "With the USB port of the chip"},
                    {"hand", "Manual"}};
    control("speed", "Speed to read and write", connection_group,
            panel_control_type::choice, speed_,
            "If errors occur, select a lower speed.")
        .options = {{"115200", "115200 baud"},
                    {"230400", "230400 baud"},
                    {"460800", "460800 baud"},
                    {"921600", "921600 baud"}};
    // Only a board that a port of Studio uses needs the question.
    if (take_over_ || (device != nullptr && !device->held_by.empty()))
        control("take_over", "Stop the port that uses the board",
                connection_group, panel_control_type::boolean, take_over_,
                "Studio stops its port while this panel uses the board. Then "
                "Studio starts the port again.");
    action("test_adapter", "Test the adapter...", connection_group, ready)
        .confirm =
        "Disconnect the wires of the adapter from the board. Connect "
        "TX of the adapter to RX of the adapter. Then start the "
        "test.";

    // The flash memory.
    constexpr const char* flash_group = "Flash memory";
    control("image", "Program to write", flash_group, panel_control_type::path,
            image_, "");
    const std::string what_is_wrong = file_trouble(file_, info);
    if (!image_.empty() && (file_ || !file_problem_.empty()))
    {
        panel_note file;
        file.id = "file";
        file.label = "This file";
        file.group = flash_group;
        file.text = !file_problem_.empty()   ? file_problem_
                    : !what_is_wrong.empty() ? what_is_wrong
                                             : file_->text;
        out.notes.push_back(std::move(file));
    }
    // Why the buttons under it are off.
    if (ready && info == nullptr)
    {
        panel_note first;
        first.id = "first";
        first.label = "Identify the board first";
        first.group = flash_group;
        first.text = "Then you can write, restore and erase. You can make a "
                     "backup at this time.";
        out.notes.push_back(std::move(first));
    }
    // A UF2 file says itself where it goes.
    const bool own_address = file_ && file_->kind == flasher::file_kind::uf2;
    if (!own_address)
    {
        const auto address = address_of(address_);
        control("address", "Write at address", flash_group,
                panel_control_type::text, address_,
                file_ && file_->address
                    ? "This is the usual address for this file."
                    : (is_beken(info)
                           ? "The address of a program is 0x11000."
                           : "The address of a full image is 0x0. The "
                             "usual address of a program is 0x10000."))
            .max_length = 16;
        if (file_ && file_->address && address != file_->address)
            out.controls.back().help = "The usual address for this file is " +
                                       hex_text(*file_->address) + ".";
    }
    const std::string no_backup =
        device != nullptr && backed_up_.contains(identity_of(*device))
            ? ""
            : " There is no backup from this session.";
    {
        panel_action& write = action(
            "write", "Write", flash_group,
            writable && !image_.empty() && (own_address || !address_.empty()) &&
                file_problem_.empty() && what_is_wrong.empty());
        write.role = panel_action_role::danger;
        write.confirm = fitting(
            "Write " + file_name(image_).substr(0, 60) +
                (own_address ? std::string() : " at " + address_) + " to the " +
                chip + "? This replaces the data at that address." + no_backup,
            max_panel_sentence);
    }
    asks(action("back_up", "Make backup...", flash_group, ready),
         panel_ask_type::path, "Save all the flash memory in",
         path_access::write);
    {
        panel_action& restore =
            action("restore", "Restore...", flash_group, writable);
        restore.role = panel_action_role::danger;
        restore.confirm =
            fitting("Replace all the data in the flash memory of the " + chip +
                        " with a backup?" + no_backup,
                    max_panel_sentence);
        asks(restore, panel_ask_type::path, "Backup to restore",
             path_access::read);
    }
    {
        panel_action& erase =
            action("erase", "Erase all", flash_group, writable);
        erase.role = panel_action_role::danger;
        erase.confirm = fitting(
            "Erase all the flash memory of the " + chip +
                "? This removes its program and its settings." + no_backup,
            max_panel_sentence);
    }

    // The log.
    constexpr const char* log_group = "Board log";
    control("listen", "Read the log", log_group, panel_control_type::boolean,
            listening_,
            "Shows the text that the board sends. The panel uses the device "
            "while this is on.")
        .enabled = true;
    {
        panel_control& baud =
            control("log_baud", "Log speed", log_group,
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
    log.text = last_lines(log_hex_ ? log_.hex(log_shown) : log_.text(log_shown),
                          log_lines);
    if (log.text.empty())
        log.text = listening_ ? "The board sent no data."
                              : "To see the text from the board, set \"Read "
                                "the log\" to on.";
    out.notes.push_back(std::move(log));
    return out;
}

} // namespace boards
