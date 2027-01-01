//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Throwaway proof: can Studio's serial transport identify and back up a Beken
// BK7231N or BK7231T?  It has no erase and no write command, on purpose.
//
// The protocol was learned from bk7231tools (MIT, Copyright (c) 2022 Khaled
// Nassar, Tom Clement; Kuba Szczodrzynski).
//

#include <vss/ports/serial_enumeration.hpp>
#include <vss/ports/serial_transport.hpp>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using steady = std::chrono::steady_clock;
using bytes = std::vector<std::uint8_t>;

class studio_port
{
public:
    explicit studio_port(const std::string& path)
        : work_(boost::asio::make_work_guard(io_)), runner_([this] { io_.run(); })
    {
        vss::serial_settings settings;
        settings.baud_rate = 115200;
        settings.follow_program = true; // lets the speed change while open
        vss::error_code ec;
        transport_ = std::make_shared<vss::serial_transport>(
            io_.get_executor(), "serial://" + path, settings, ec);
        if (ec || !transport_->is_open())
        {
            stop();
            throw std::runtime_error("cannot open " + path + ": " +
                                     (ec ? ec.message() : "it did not open"));
        }
        read_more();
    }

    ~studio_port()
    {
        std::promise<void> closed;
        boost::asio::post(io_, [&] { transport_->close(); closed.set_value(); });
        closed.get_future().wait();
        stop();
    }

    studio_port(const studio_port&) = delete;
    studio_port& operator=(const studio_port&) = delete;

    void lines(bool dtr, bool rts)
    {
        transport_->set_control_line(vss::control_line::dtr, dtr);
        transport_->set_control_line(vss::control_line::rts, rts);
    }

    void speed(unsigned rate)
    {
        vss::line_format format;
        format.baud_rate = rate;
        std::promise<void> applied;
        boost::asio::post(io_, [&] {
            transport_->apply_peer_format(format);
            applied.set_value();
        });
        applied.get_future().wait();
        const auto now = transport_->peer_format();
        if (!now || now->baud_rate != rate)
            throw std::runtime_error("this port does not take the speed " +
                                     std::to_string(rate));
    }

    void write(const bytes& data)
    {
        // The handler can outlive a call that timed out, so it owns the bytes.
        const auto kept = std::make_shared<bytes>(data);
        const auto until = steady::now() + 2s;
        std::size_t sent = 0;
        while (sent < kept->size())
        {
            using outcome = std::pair<boost::system::error_code, std::size_t>;
            const auto done = std::make_shared<std::promise<outcome>>();
            auto result = done->get_future();
            boost::asio::post(io_, [to = transport_, kept, sent, done] {
                to->async_write_some(
                    boost::asio::buffer(kept->data() + sent, kept->size() - sent),
                    [kept, done](boost::system::error_code ec, std::size_t n)
                    { done->set_value({ec, n}); });
            });
            if (result.wait_until(until) != std::future_status::ready)
            {
                transport_->cancel();
                throw std::runtime_error("the port does not send");
            }
            const auto [ec, count] = result.get();
            if (ec)
                throw std::runtime_error("sending failed: " + ec.message());
            sent += count;
        }
    }

    std::optional<std::uint8_t> read_byte(steady::time_point until)
    {
        std::unique_lock lock(mutex_);
        arrived_.wait_until(lock, until,
                            [&] { return failed_ || !received_.empty(); });
        if (received_.empty())
        {
            if (failed_)
                throw std::runtime_error("the port is gone");
            return std::nullopt;
        }
        const std::uint8_t value = received_.front();
        received_.pop_front();
        return value;
    }

    void forget_input()
    {
        std::lock_guard lock(mutex_);
        received_.clear();
    }

private:
    void stop()
    {
        work_.reset();
        io_.stop();
        runner_.join();
    }

    void read_more()
    {
        auto into = std::make_shared<std::array<char, 4096>>();
        transport_->async_read_some(
            boost::asio::buffer(*into),
            [this, into](boost::system::error_code ec, std::size_t size)
            {
                // A chip that loses power sends breaks and framing errors.
                const bool go_on = !ec || transport_->is_line_error(ec);
                {
                    std::lock_guard lock(mutex_);
                    for (std::size_t i = 0; i < size; ++i)
                        received_.push_back(static_cast<std::uint8_t>((*into)[i]));
                    if (!go_on)
                        failed_ = true;
                }
                arrived_.notify_all();
                if (go_on)
                    read_more();
            });
    }

    boost::asio::io_context io_;
    boost::asio::executor_work_guard<boost::asio::io_context::executor_type> work_;
    std::shared_ptr<vss::serial_transport> transport_;
    std::mutex mutex_;
    std::condition_variable arrived_;
    std::deque<std::uint8_t> received_;
    bool failed_ = false;
    std::thread runner_;
};

void put32(bytes& to, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        to.push_back(static_cast<std::uint8_t>(value >> shift));
}

std::uint32_t get32(const bytes& from, std::size_t at)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i)
        value |= std::uint32_t{from.at(at + i)} << (8 * i);
    return value;
}

std::uint32_t crc32(const bytes& data)
{
    std::uint32_t crc = 0xFFFFFFFF;
    for (const std::uint8_t value : data)
    {
        crc ^= value;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320U : 0U);
    }
    return ~crc;
}

/// The only commands this program can send.  None of them changes the flash.
enum class command : std::uint8_t
{
    link_check = 0x00,
    read_register = 0x03,
    reboot = 0x0E,
    set_speed = 0x0F,
    check_crc = 0x10,
    flash_read_4k = 0x09, // long
    flash_read_id = 0x0E, // long
};

struct known_bootloader
{
    std::uint32_t crc;
    const char* chip;
    const char* version;
    bool rom; // the chip answers from ROM, with the full set of commands
};

// CRC of the first bytes of the bootloader, from bk7231tools.
constexpr known_bootloader bootloaders[] = {
    {0xE14191BA, "BK7231N", "1.0.1", true},
    {0x9B49BF9C, "BK7231N", "3.0.1", true},
    {0xC1ECA871, "BK7231T", "1.0.1", false},
    {0x4B31E44D, "BK7231T", "1.0.3", false},
    {0xBA54C1B8, "BK7231T", "1.0.5", false},
    {0xE5CBC953, "BK7231T", "1.0.6", false},
};

class beken_chip
{
public:
    explicit beken_chip(studio_port& port) : port_(port) {}

    /// The chip listens only for a moment after it starts, so this keeps
    /// asking until it answers.
    bool link(std::chrono::seconds patience, bool use_lines)
    {
        const auto started = steady::now();
        int step = 0;
        bool linked = false;
        while (!linked && steady::now() - started < patience)
        {
            // RTS wired to CEN: 200 ms in reset while the asking goes on.
            if (use_lines && step == 0)
            {
                port_.lines(true, true);
                step = 1;
            }
            else if (use_lines && step == 1 && steady::now() - started > 200ms)
            {
                port_.lines(false, false);
                step = 2;
            }
            const auto answer = ask(command::link_check, {}, 0x01, 5ms);
            linked = answer && answer->size() == 1 && answer->front() == 0;
        }
        if (use_lines)
            port_.lines(false, false);
        std::this_thread::sleep_for(50ms);
        port_.forget_input();
        return linked;
    }

    /// `told` is the flash size the person gave, or 0.
    void identify(std::uint32_t told)
    {
        const std::uint32_t crc = range_crc(0, 256);
        for (const auto& known : bootloaders)
            if (known.crc == crc)
                bootloader_ = &known;
        if (bootloader_ != nullptr)
            rom_ = bootloader_->rom;
        else
        {
            // The ROM counts the end of a CRC range in, a bootloader doesn't.
            bytes sample = read_block(0x11000);
            const std::uint32_t seen = range_crc(0x11000, 0x11100);
            sample.resize(257);
            const bool inclusive = seen == crc32(sample);
            sample.resize(256);
            if (!inclusive && seen != crc32(sample))
                throw std::runtime_error("the chip's CRC does not match its data");
            rom_ = inclusive;
        }
        std::printf("bootloader  %s (CRC %08X)\n",
                    bootloader_ == nullptr
                        ? "unknown"
                        : (std::string(bootloader_->chip) + " " +
                           bootloader_->version).c_str(),
                    crc);
        std::printf("answers from  %s\n", rom_ ? "ROM" : "bootloader in flash");

        if (rom_)
        {
            bytes address;
            put32(address, 0x800000);
            const bytes chip = must(ask(command::read_register, address, 0x03, 1s),
                                    "reading the chip ID");
            const std::uint32_t id = get32(chip, 4);
            std::printf("chip ID  %X%s\n", id,
                        id == 0x7231C ? " (BK7231N)" : "");

            bytes query;
            put32(query, 0x9F);
            const bytes flash = must(ask_long(command::flash_read_id, query, 1s),
                                     "reading the flash ID");
            // status, unused, manufacturer, type, size
            if (flash.size() != 5 || flash[4] < 16 || flash[4] > 24)
                throw std::runtime_error("the flash ID makes no sense");
            flash_ = 1U << flash[4];
            std::printf("flash ID  %02X %02X %02X\n", flash[2], flash[3], flash[4]);
        }
        else if (bootloader_ != nullptr)
            flash_ = 0x200000;
        else if (told != 0)
            flash_ = told;
        else
            throw std::runtime_error("this bootloader is not known, so the flash "
                                     "size is not known either; say it with "
                                     "--flash-kb");
        std::printf("flash  %u KB\n", flash_ / 1024);
    }

    void speed(unsigned rate)
    {
        bytes wanted;
        put32(wanted, rate);
        wanted.push_back(20); // ms the chip waits before it changes
        port_.forget_input();
        send(command::set_speed, wanted, false);
        std::this_thread::sleep_for(10ms);
        port_.speed(rate);
        const auto echo = receive(static_cast<std::uint8_t>(command::set_speed),
                                  false, 1s);
        if (!echo || *echo != wanted)
            throw std::runtime_error("the chip did not change its speed");
    }

    /// One 4 KB block, checked against the CRC the chip works out itself.
    bytes checked_block(std::uint32_t at)
    {
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            try
            {
                bytes block = read_block(at);
                if (range_crc(at, at + 4096) == crc32(block))
                    return block;
                std::fprintf(stderr, "block %06X: wrong CRC, again\n", at);
            }
            catch (const no_answer& failure)
            {
                std::fprintf(stderr, "block %06X: %s, again\n", at, failure.what());
            }
            port_.forget_input();
        }
        throw std::runtime_error("the flash could not be read");
    }

    void restart() { send(command::reboot, {0xA5}, false); }

    std::uint32_t flash() const { return flash_; }

private:
    struct no_answer : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    static bytes must(std::optional<bytes> answer, const char* doing)
    {
        if (!answer)
            throw no_answer(std::string(doing) + ": no answer");
        return std::move(*answer);
    }

    void send(command code, const bytes& data, bool is_long)
    {
        bytes out{0x01, 0xE0, 0xFC};
        const std::size_t size = data.size() + 1;
        if (is_long)
        {
            out.insert(out.end(), {0xFF, 0xF4, static_cast<std::uint8_t>(size),
                                   static_cast<std::uint8_t>(size >> 8)});
        }
        else
            out.push_back(static_cast<std::uint8_t>(size));
        out.push_back(static_cast<std::uint8_t>(code));
        out.insert(out.end(), data.begin(), data.end());
        port_.write(out);
    }

    /// Short: 04 0E size 01 E0 FC code data.  Long: 04 0E FF 01 E0 FC F4
    /// size(2) code data.  Anything else on the line is skipped.
    std::optional<bytes> receive(std::uint8_t code, bool is_long,
                                 std::chrono::milliseconds patience)
    {
        const auto until = steady::now() + patience;
        const auto next = [&] { return port_.read_byte(until); };
        std::uint8_t before = 0;
        while (const auto value = next())
        {
            if (!(before == 0x04 && *value == 0x0E))
            {
                before = *value;
                continue;
            }
            before = 0;
            const auto first = next();
            if (!first || is_long != (*first == 0xFF))
                continue;
            if (next() != 0x01 || next() != 0xE0 || next() != 0xFC)
                continue;
            std::size_t size = *first;
            if (is_long)
            {
                if (next() != 0xF4)
                    continue;
                const auto low = next();
                const auto high = next();
                if (!low || !high)
                    return std::nullopt;
                size = (*low | std::size_t{*high} << 8) + 3U;
            }
            if (size < 4 || next() != code)
                continue;
            bytes data;
            while (data.size() < size - 4)
            {
                const auto part = next();
                if (!part)
                    return std::nullopt;
                data.push_back(*part);
            }
            return data;
        }
        return std::nullopt;
    }

    std::optional<bytes> ask(command code, const bytes& data, std::uint8_t answer,
                             std::chrono::milliseconds patience)
    {
        send(code, data, false);
        return receive(answer, false, patience);
    }

    std::optional<bytes> ask_long(command code, const bytes& data,
                                  std::chrono::milliseconds patience)
    {
        send(code, data, true);
        return receive(static_cast<std::uint8_t>(code), true, patience);
    }

    /// Addresses after the end of the flash wrap round to its start.  The
    /// BK7231T refuses to read its bootloader at the plain address.
    std::uint32_t wrapped(std::uint32_t at) const { return at + flash_; }

    std::uint32_t range_crc(std::uint32_t from, std::uint32_t to)
    {
        bytes range;
        put32(range, wrapped(from));
        put32(range, wrapped(rom_ ? to - 1 : to));
        return ~get32(must(ask(command::check_crc, range, 0x10, 1s),
                           "asking for a CRC"), 0);
    }

    bytes read_block(std::uint32_t at)
    {
        bytes where;
        put32(where, wrapped(at));
        bytes answer = must(ask_long(command::flash_read_4k, where, 1s), "reading");
        if (answer.size() != 5 + 4096 || answer[0] != 0 ||
            get32(answer, 1) != wrapped(at))
            throw no_answer("the chip sent something else");
        answer.erase(answer.begin(), answer.begin() + 5);
        return answer;
    }

    studio_port& port_;
    const known_bootloader* bootloader_ = nullptr;
    bool rom_ = false;
    std::uint32_t flash_ = 0;
};

int usage()
{
    std::puts("beken_proof list\n"
              "beken_proof PORT info\n"
              "beken_proof PORT backup FILE\n"
              "Options after the command: --baud N (backup speed, default 460800),\n"
              "--wait N (seconds to wait for the chip, default 60),\n"
              "--reset (RTS is wired to CEN; otherwise cut the power for a moment\n"
              "when the program asks),\n"
              "--flash-kb N (flash size, for a bootloader it does not know).\n"
              "This program cannot erase or write a chip.");
    return 2;
}

int run(const std::vector<std::string>& words)
{
    unsigned baud = 460800;
    int patience = 60;
    bool use_lines = false;
    std::uint32_t told = 0;
    std::vector<std::string> plain;
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i] == "--baud" && i + 1 < words.size())
            baud = static_cast<unsigned>(std::stoul(words[++i]));
        else if (words[i] == "--wait" && i + 1 < words.size())
            patience = std::stoi(words[++i]);
        else if (words[i] == "--flash-kb" && i + 1 < words.size())
            told = static_cast<std::uint32_t>(std::stoul(words[++i])) * 1024;
        else if (words[i] == "--reset")
            use_lines = true;
        else
            plain.push_back(words[i]);
    }
    if (plain.size() == 1 && plain[0] == "list")
    {
        for (const auto& device : vss::enumerate_serial_devices())
            if (!device.virtual_device)
                std::printf("%-14s %s\n", device.path.c_str(),
                            device.description.c_str());
        return 0;
    }
    const bool info = plain.size() == 2 && plain[1] == "info";
    const bool backup = plain.size() == 3 && plain[1] == "backup";
    if (!info && !backup)
        return usage();

    std::ofstream out;
    if (backup)
    {
        if (std::ifstream(plain[2]))
            throw std::runtime_error(plain[2] + " exists already");
        out.open(plain[2], std::ios::binary);
        if (!out)
            throw std::runtime_error("cannot write " + plain[2]);
    }

    studio_port port(plain[0]);
    beken_chip chip(port);
    std::printf("opened %s, %s\n", plain[0].c_str(),
                use_lines ? "resetting the chip"
                          : "now cut the chip's power for a moment");
    if (!chip.link(std::chrono::seconds(patience), use_lines))
        throw std::runtime_error("the chip did not answer");
    std::puts("linked");

    // Whatever happens next, the chip is started again at the end.
    struct restart
    {
        beken_chip& chip;
        ~restart()
        {
            try
            {
                chip.restart();
                std::this_thread::sleep_for(50ms);
            }
            catch (const std::exception&)
            {
                std::fputs("the chip was not started again\n", stderr);
            }
        }
    } const at_end{chip};

    chip.identify(told);
    if (info)
        return 0;

    if (baud != 115200)
        chip.speed(baud);
    const auto started = steady::now();
    for (std::uint32_t at = 0; at < chip.flash(); at += 4096)
    {
        const bytes block = chip.checked_block(at);
        out.write(reinterpret_cast<const char*>(block.data()),
                  static_cast<std::streamsize>(block.size()));
    }
    out.close();
    if (!out)
        throw std::runtime_error("the backup was not written in full");
    const double seconds =
        std::chrono::duration<double>(steady::now() - started).count();
    std::printf("backed up %u KB in %.1f s at %u, every block checked\n",
                chip.flash() / 1024, seconds, baud);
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
