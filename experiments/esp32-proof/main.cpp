//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Throwaway proof: can Studio's serial transport carry an ESP32 flash job?
// It resets, identifies, backs up, writes and verifies a board with
// Espressif's esp-serial-flasher.  The port callbacks below need exactly what a
// "device session" of the plugin API would have to offer: write, read, speed,
// DTR and RTS, and opening the port again after a USB reset.
//

#include <vss/ports/serial_enumeration.hpp>
#include <vss/ports/serial_transport.hpp>

#include <esp_loader.h>
#include <esp_loader_io.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using steady = std::chrono::steady_clock;

constexpr const char* chip_names[] = {
    "ESP8266",  "ESP32",    "ESP32-S2",  "ESP32-C3",  "ESP32-S3",
    "ESP32-C2", "ESP32-C5", "ESP32-H2",  "ESP32-C6",  "ESP32-P4",
    "ESP32-C61", "ESP32-S31", "ESP32-H21", "ESP32-H4"};

bool contains_no_case(std::string text, std::string part)
{
    const auto upper = [](std::string& s)
    {
        std::ranges::transform(s, s.begin(), [](unsigned char c)
                               { return static_cast<char>(std::toupper(c)); });
    };
    upper(text);
    upper(part);
    return text.contains(part);
}

/// Espressif's built-in USB-Serial/JTAG: it needs another reset sequence, and
/// the port can go away for a moment when the chip restarts.
bool is_usb_jtag(const vss::serial_device_info& device)
{
    for (const std::string& text : {device.hardware_id, device.identity})
        if (contains_no_case(text, "303A") && contains_no_case(text, "1001"))
            return true;
    return false;
}

class studio_port
{
public:
    studio_port(std::string path, bool usb_jtag)
        : path_(std::move(path)), usb_jtag_(usb_jtag),
          work_(boost::asio::make_work_guard(io_)),
          runner_([this] { io_.run(); })
    {
        base_ = {{&operations}, this};
        for (const auto& device : vss::enumerate_serial_devices())
            if (device.path == path_ && !device.identity.empty())
                identity_ = device.identity;
    }

    ~studio_port()
    {
        close();
        work_.reset();
        io_.stop();
        runner_.join();
    }

    studio_port(const studio_port&) = delete;
    studio_port& operator=(const studio_port&) = delete;

    esp_loader_port_t* base() { return &base_.base; }

    bool open()
    {
        vss::serial_settings settings;
        settings.baud_rate = rate_;
        settings.follow_program = true; // lets the speed change while open
        vss::error_code ec;
        auto made = std::make_shared<vss::serial_transport>(
            io_.get_executor(), "serial://" + path_, settings, ec);
        if (ec || !made->is_open())
        {
            last_error_ = ec ? ec.message() : "the port did not open";
            return false;
        }
        transport_ = std::move(made);
        {
            std::lock_guard lock(mutex_);
            received_.clear();
            failed_ = false;
        }
        read_more(transport_);
        return true;
    }

    void close()
    {
        if (!transport_)
            return;
        std::promise<void> closed;
        boost::asio::post(io_, [&] { transport_->close(); closed.set_value(); });
        closed.get_future().wait();
        transport_.reset();
    }

    const std::string& last_error() const { return last_error_; }
    const std::string& path() const { return path_; }

private:
    struct chunk
    {
        std::array<char, 4096> bytes;
    };

    struct handle
    {
        esp_loader_port_t base;
        studio_port* owner;
    };

    static studio_port& self(esp_loader_port_t* port)
    {
        // The base is the first member of `handle`, so the addresses agree.
        return *reinterpret_cast<handle*>(port)->owner;
    }

    void read_more(const std::shared_ptr<vss::serial_transport>& from)
    {
        auto into = std::make_shared<chunk>();
        from->async_read_some(
            boost::asio::buffer(into->bytes),
            [this, from, into](boost::system::error_code ec, std::size_t size)
            {
                const bool go_on = !ec || from->is_line_error(ec);
                {
                    std::lock_guard lock(mutex_);
                    received_.insert(received_.end(), into->bytes.begin(),
                                     into->bytes.begin() +
                                         static_cast<std::ptrdiff_t>(size));
                    if (!go_on)
                        failed_ = true;
                }
                arrived_.notify_all();
                if (go_on)
                    read_more(from);
            });
    }

    void lines(bool dtr, bool rts)
    {
        // DTR first, so that going from reset to boot passes through "both on"
        // and the board never leaves reset with BOOT high.  Each call is one
        // driver call, as in esptool on Windows.
        if (transport_)
        {
            transport_->set_control_line(vss::control_line::dtr, dtr);
            transport_->set_control_line(vss::control_line::rts, rts);
        }
    }

    void forget_input()
    {
        std::lock_guard lock(mutex_);
        received_.clear();
    }

    /// Waits for a built-in USB port that went away, and opens it again.
    void open_again()
    {
        const auto until = steady::now() + 5s;
        std::this_thread::sleep_for(300ms);
        close();
        while (steady::now() < until)
        {
            for (const auto& device : vss::enumerate_serial_devices())
                if (!identity_.empty() && device.identity == identity_)
                    path_ = device.path;
            if (open())
                return;
            std::this_thread::sleep_for(100ms);
        }
        std::fprintf(stderr, "the board did not come back: %s\n",
                     last_error_.c_str());
    }

    static void enter_bootloader(esp_loader_port_t* port)
    {
        studio_port& me = self(port);
        // DTR on pulls BOOT low, RTS on pulls RESET low.
        if (me.usb_jtag_)
        {
            me.lines(false, false);
            std::this_thread::sleep_for(100ms);
            me.lines(true, false);
            std::this_thread::sleep_for(100ms);
            if (me.transport_)
                me.transport_->set_control_line(vss::control_line::rts, true);
            me.lines(false, true);
            std::this_thread::sleep_for(100ms);
            me.lines(false, false);
            me.open_again();
        }
        else
        {
            me.lines(false, false);
            me.lines(false, true);
            std::this_thread::sleep_for(100ms);
            me.lines(true, false);
            std::this_thread::sleep_for(50ms);
            me.lines(false, false);
        }
        me.forget_input();
    }

    static void reset_target(esp_loader_port_t* port)
    {
        studio_port& me = self(port);
        me.lines(false, true);
        std::this_thread::sleep_for(100ms);
        me.lines(false, false);
    }

    static void start_timer(esp_loader_port_t* port, std::uint32_t ms)
    {
        self(port).deadline_ = steady::now() + std::chrono::milliseconds(ms);
    }

    static std::uint32_t remaining_time(esp_loader_port_t* port)
    {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            self(port).deadline_ - steady::now());
        return left.count() > 0 ? static_cast<std::uint32_t>(left.count()) : 0U;
    }

    static void delay_ms(esp_loader_port_t*, std::uint32_t ms)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }

    static void log(esp_loader_port_t*, esp_loader_log_level_t,
                    const char* format, va_list arguments)
    {
        std::vfprintf(stderr, format, arguments);
        std::fputc('\n', stderr);
    }

    static esp_loader_error_t change_rate(esp_loader_port_t* port,
                                          std::uint32_t rate)
    {
        studio_port& me = self(port);
        if (!me.transport_)
            return ESP_LOADER_ERROR_FAIL;
        vss::line_format format;
        format.baud_rate = rate;
        std::promise<void> applied;
        boost::asio::post(me.io_, [&] {
            me.transport_->apply_peer_format(format);
            applied.set_value();
        });
        applied.get_future().wait();
        const auto now = me.transport_->peer_format();
        if (!now || now->baud_rate != rate)
            return ESP_LOADER_ERROR_FAIL;
        me.rate_ = rate;
        return ESP_LOADER_SUCCESS;
    }

    static esp_loader_error_t write(esp_loader_port_t* port,
                                    const std::uint8_t* data,
                                    std::uint16_t size, std::uint32_t timeout)
    {
        studio_port& me = self(port);
        const auto until = steady::now() + std::chrono::milliseconds(timeout);
        // The handler can outlive a call that timed out, so it owns the bytes.
        const auto bytes =
            std::make_shared<std::vector<std::uint8_t>>(data, data + size);
        std::size_t sent = 0;
        while (sent < size)
        {
            if (!me.transport_)
                return ESP_LOADER_ERROR_FAIL;
            using outcome = std::pair<boost::system::error_code, std::size_t>;
            const auto done = std::make_shared<std::promise<outcome>>();
            auto result = done->get_future();
            boost::asio::post(me.io_, [to = me.transport_, bytes, sent, done] {
                to->async_write_some(
                    boost::asio::buffer(bytes->data() + sent,
                                        bytes->size() - sent),
                    [bytes, done](boost::system::error_code ec, std::size_t n)
                    { done->set_value({ec, n}); });
            });
            if (result.wait_until(until) != std::future_status::ready)
            {
                me.transport_->cancel();
                return ESP_LOADER_ERROR_TIMEOUT;
            }
            const auto [ec, count] = result.get();
            if (ec)
                return ESP_LOADER_ERROR_FAIL;
            sent += count;
        }
        return ESP_LOADER_SUCCESS;
    }

    static esp_loader_error_t read(esp_loader_port_t* port, std::uint8_t* data,
                                   std::uint16_t size, std::uint32_t timeout)
    {
        studio_port& me = self(port);
        std::unique_lock lock(me.mutex_);
        const bool ready = me.arrived_.wait_for(
            lock, std::chrono::milliseconds(timeout),
            [&] { return me.failed_ || me.received_.size() >= size; });
        if (me.received_.size() < size)
            return ready ? ESP_LOADER_ERROR_FAIL : ESP_LOADER_ERROR_TIMEOUT;
        std::copy_n(me.received_.begin(), size, data);
        me.received_.erase(me.received_.begin(), me.received_.begin() + size);
        return ESP_LOADER_SUCCESS;
    }

    static const esp_loader_port_ops_t operations;

    handle base_{};
    std::string path_;
    std::string identity_;
    std::string last_error_;
    bool usb_jtag_ = false;
    unsigned rate_ = 115200;
    steady::time_point deadline_{};

    boost::asio::io_context io_;
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type>
        work_;
    std::shared_ptr<vss::serial_transport> transport_;
    std::mutex mutex_;
    std::condition_variable arrived_;
    std::deque<std::uint8_t> received_;
    bool failed_ = false;
    std::thread runner_;
};

const esp_loader_port_ops_t studio_port::operations = {
    .init = nullptr,
    .deinit = nullptr,
    .enter_bootloader = &studio_port::enter_bootloader,
    .reset_target = &studio_port::reset_target,
    .start_timer = &studio_port::start_timer,
    .remaining_time = &studio_port::remaining_time,
    .delay_ms = &studio_port::delay_ms,
    .log = &studio_port::log,
    .log_hex = nullptr,
    .change_transmission_rate = &studio_port::change_rate,
    .write = &studio_port::write,
    .read = &studio_port::read,
    .spi_set_cs = nullptr,
    .sdio_write = nullptr,
    .sdio_read = nullptr,
    .sdio_card_init = nullptr,
};

void check(esp_loader_error_t result, const char* doing)
{
    if (result != ESP_LOADER_SUCCESS)
        throw std::runtime_error(std::string(doing) + " failed, error " +
                                 std::to_string(static_cast<int>(result)));
}

std::vector<std::uint8_t> load(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot read " + path);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

int usage()
{
    std::puts("esp32_proof list\n"
              "esp32_proof PORT info              read only\n"
              "esp32_proof PORT backup FILE       read only\n"
              "esp32_proof PORT write OFFSET FILE --mac aa:bb:cc:dd:ee:ff\n"
              "                                  overwrites that part of the flash,\n"
              "                                  only on the board with that MAC\n"
              "Options after the command: --baud N (default 460800), --no-stub,\n"
              "--size N (backup only the first N bytes, rounded up to 64 KB),\n"
              "--usb-jtag or --uart (the reset to use; found by itself otherwise)");
    return 2;
}

int run(std::vector<std::string> words)
{
    unsigned baud = 460800;
    std::uint32_t limit = 0;
    std::string expected_mac;
    bool stub = true;
    std::optional<bool> forced_jtag;
    std::vector<std::string> plain;
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i] == "--baud" && i + 1 < words.size())
            baud = static_cast<unsigned>(std::stoul(words[++i]));
        else if (words[i] == "--size" && i + 1 < words.size())
            limit = static_cast<std::uint32_t>(std::stoul(words[++i], nullptr, 0));
        else if (words[i] == "--mac" && i + 1 < words.size())
            expected_mac = words[++i];
        else if (words[i] == "--no-stub")
            stub = false;
        else if (words[i] == "--usb-jtag")
            forced_jtag = true;
        else if (words[i] == "--uart")
            forced_jtag = false;
        else
            plain.push_back(words[i]);
    }

    const auto devices = vss::enumerate_serial_devices();
    if (plain.size() == 1 && plain[0] == "list")
    {
        for (const auto& device : devices)
            if (!device.virtual_device)
                std::printf("%-14s %s%s\n", device.path.c_str(),
                            device.description.c_str(),
                            is_usb_jtag(device) ? "  [built-in USB]" : "");
        return 0;
    }
    const bool info = plain.size() == 2 && plain[1] == "info";
    const bool backup = plain.size() == 3 && plain[1] == "backup";
    const bool write = plain.size() == 4 && plain[1] == "write";
    if (!info && !backup && !write)
        return usage();

    // Everything that can be wrong with the file is found before the board is
    // touched.
    std::vector<std::uint8_t> image;
    std::uint32_t offset = 0;
    if (write)
    {
        offset = static_cast<std::uint32_t>(std::stoul(plain[2], nullptr, 0));
        if (expected_mac.empty())
            throw std::runtime_error("say which board to write to with --mac");
        image = load(plain[3]);
        if (image.empty() || offset % 4096 != 0)
            throw std::runtime_error("the file is empty, or the offset is not "
                                     "a multiple of 0x1000");
        image.resize((image.size() + 3) / 4 * 4, 0xFF);
    }

    bool jtag = false;
    for (const auto& device : devices)
        if (device.path == plain[0])
            jtag = is_usb_jtag(device);
    jtag = forced_jtag.value_or(jtag);

    studio_port port(plain[0], jtag);
    if (!port.open())
        throw std::runtime_error("cannot open " + plain[0] + ": " +
                                 port.last_error());
    std::printf("opened %s, %s reset\n", plain[0].c_str(),
                jtag ? "built-in USB" : "DTR/RTS");

    esp_loader_t loader{};
    check(esp_loader_init_serial(&loader, port.base()), "starting the library");
    esp_loader_connect_args_t arguments = ESP_LOADER_CONNECT_DEFAULT();
    check(stub ? esp_loader_connect_with_stub(&loader, &arguments)
               : esp_loader_connect(&loader, &arguments),
          "connecting");

    // Whatever happens next, the board is started again at the end.
    struct restart
    {
        esp_loader_t* loader;
        ~restart() { esp_loader_reset_target(loader); }
    } const at_end{&loader};

    const target_chip_t chip = esp_loader_get_target(&loader);
    std::uint32_t flash = 0;
    std::array<std::uint8_t, 6> mac{};
    check(esp_loader_flash_detect_size(&loader, &flash), "reading the flash size");
    check(esp_loader_read_mac(&loader, mac.data()), "reading the MAC address");
    char mac_text[18];
    std::snprintf(mac_text, sizeof mac_text, "%02x:%02x:%02x:%02x:%02x:%02x",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    std::printf("chip  %s\nflash %u KB\nmac   %s\n",
                static_cast<std::size_t>(chip) < std::size(chip_names)
                    ? chip_names[chip] : "unknown",
                flash / 1024, mac_text);
    if (!expected_mac.empty() &&
        !(expected_mac.size() == 17 && contains_no_case(mac_text, expected_mac)))
        throw std::runtime_error("this is not the board with the MAC address " +
                                 expected_mac + "; nothing was written");

    esp_loader_security_state_t security{};
    check(esp_loader_get_security_state(&loader, &security),
          "reading the security state");
    const bool locked = security.flash_encryption || security.secure_boot_v1 ||
                        security.secure_boot_v2 || security.secure_download_mode;
    std::printf("security features in use: %s\n", locked ? "yes" : "none");
    if (info)
        return 0;

    if (baud != 115200)
    {
        check(esp_loader_change_transmission_rate(&loader, baud),
              "changing the speed");
        std::printf("speed %u\n", baud);
    }
    const auto started = steady::now();
    const auto report = [&](const char* what, std::size_t bytes)
    {
        const double seconds =
            std::chrono::duration<double>(steady::now() - started).count();
        std::printf("%s %zu bytes in %.1f s (%.0f KB/s)\n", what, bytes, seconds,
                    static_cast<double>(bytes) / 1024.0 / seconds);
    };

    if (backup)
    {
        std::ofstream out(plain[2], std::ios::binary);
        if (!out)
            throw std::runtime_error("cannot write " + plain[2]);
        std::vector<std::uint8_t> part(65536);
        const std::uint32_t wanted =
            limit == 0 ? flash : std::min(flash, (limit + 65535) / 65536 * 65536);
        for (std::uint32_t at = 0; at < wanted;
             at += static_cast<std::uint32_t>(part.size()))
        {
            check(esp_loader_flash_read(&loader, part.data(), at,
                                        static_cast<std::uint32_t>(part.size())),
                  "reading the flash");
            out.write(reinterpret_cast<const char*>(part.data()),
                      static_cast<std::streamsize>(part.size()));
        }
        out.close();
        if (!out)
            throw std::runtime_error("the backup was not written in full");
        report("backed up", wanted);
        return 0;
    }

    if (locked)
        throw std::runtime_error("this board uses security features; the proof "
                                 "does not write to it");
    if (std::uint64_t{offset} + image.size() > flash)
        throw std::runtime_error("the file does not fit in the flash");
    esp_loader_flash_cfg_t job{};
    job.offset = offset;
    job.image_size = static_cast<std::uint32_t>(image.size());
    job.block_size = stub ? 4096 : 1024;
    check(esp_loader_flash_start(&loader, &job), "erasing");
    for (std::size_t at = 0; at < image.size(); at += job.block_size)
    {
        const auto size = static_cast<std::uint32_t>(
            std::min<std::size_t>(job.block_size, image.size() - at));
        check(esp_loader_flash_write(&loader, &job, image.data() + at, size),
              "writing");
    }
    check(esp_loader_flash_finish(&loader, &job), "verifying (MD5)");
    report("written and verified", image.size());
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    try
    {
        return run({argv + 1, argv + argc});
    }
    catch (const std::exception& failure)
    {
        std::fprintf(stderr, "%s\n", failure.what());
        return 1;
    }
}
