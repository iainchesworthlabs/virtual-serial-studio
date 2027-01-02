// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// The ESP32 family and the ESP8266, through Espressif's esp-serial-flasher.
// That is C code, so an exception of the caller's port can't pass through it:
// it is kept, the C code is told of a failure, and the exception goes on when
// the C code has returned.

#include "chips.hpp"

#include <esp_loader.h>
#include <esp_loader_io.h>

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

namespace board_flasher
{
namespace
{

constexpr std::uint32_t sector = 4096;
/// A part that is read at once, with one sum for it.
constexpr std::uint32_t read_part = 65536;
/// A part that is erased at once, so that there is progress to tell.
constexpr std::uint32_t erase_part = 1024 * 1024;
constexpr std::uint32_t write_part = 4096;
constexpr int attempts = 5;
/// A chip with its own USB port is gone for this long when it restarts.
constexpr milliseconds usb_gone{300};
constexpr milliseconds usb_back{10000};

const char* name_of(target_chip_t chip)
{
    switch (chip)
    {
    case ESP8266_CHIP:
        return "ESP8266";
    case ESP32_CHIP:
        return "ESP32";
    case ESP32S2_CHIP:
        return "ESP32-S2";
    case ESP32C3_CHIP:
        return "ESP32-C3";
    case ESP32S3_CHIP:
        return "ESP32-S3";
    case ESP32C2_CHIP:
        return "ESP32-C2";
    case ESP32C5_CHIP:
        return "ESP32-C5";
    case ESP32H2_CHIP:
        return "ESP32-H2";
    case ESP32C6_CHIP:
        return "ESP32-C6";
    case ESP32P4_CHIP:
        return "ESP32-P4";
    case ESP32C61_CHIP:
        return "ESP32-C61";
    case ESP32S31_CHIP:
        return "ESP32-S31";
    case ESP32H21_CHIP:
        return "ESP32-H21";
    case ESP32H4_CHIP:
        return "ESP32-H4";
    default:
        return "";
    }
}

line_step step(bool dtr, bool rts, int wait_ms = 0)
{
    line_step out;
    out.dtr = dtr;
    out.rts = rts;
    out.wait = milliseconds{wait_ms};
    return out;
}

/// The start of each reset through the USB port inside a chip.  There DTR
/// alone sets a flag that sends the next start into the bootloader, only both
/// off clear it, and RTS alone restarts the chip.  Opening the port passes
/// through DTR alone, so the flag is set.  RTS goes off first, because DTR off
/// first would be a restart.
std::vector<line_step> lines_off()
{
    line_step rts_off;
    rts_off.rts = false;
    line_step dtr_off;
    dtr_off.dtr = false;
    dtr_off.wait = milliseconds{100};
    return {rts_off, dtr_off};
}

class esp_board final : public board
{
public:
    explicit esp_board(port& through)
        : port_(through), reader_(through), link_{{&operations}, this}
    {
    }

    void connect(const connect_options& options)
    {
        info_.kind = family::esp;
        info_.sector_size = sector;
        reset_ = options.reset;

        const bool forever = options.timeout.count() <= 0;
        patience time(options.timeout);
        // Each try asks for about a second, and starts with a reset.
        for (;;)
        {
            reset_done_ = false;
            const esp_loader_error_t result = try_to_connect();
            if (result == ESP_LOADER_SUCCESS)
                break;
            time.spend(milliseconds{1000});
            const bool may_pass = result == ESP_LOADER_ERROR_TIMEOUT ||
                                  result == ESP_LOADER_ERROR_INVALID_RESPONSE;
            if (!may_pass || (!forever && time.left().count() <= 0))
                check(result, "connect to the chip");
        }
        identify();
    }

    void set_speed(std::uint32_t baud) override
    {
        check(esp_loader_change_transmission_rate(&loader_, baud),
              "change the speed");
    }

    bool restart(std::uint32_t program_baud) override
    {
        flush();
        if (reset_ == reset_kind::by_hand)
        {
            port_.set_speed(program_baud);
            return false;
        }
        if (reset_ == reset_kind::lines)
        {
            port_.set_speed(program_baud);
            reader_.discard();
            port_.set_lines({step(false, true, 100), step(false, false)});
            return true;
        }
        auto steps = lines_off();
        steps.insert(steps.end(), {step(false, true, 100), step(false, false)});
        port_.set_lines(steps);
        pause(port_, usb_gone);
        port_.reopen(usb_back);
        return true;
    }

private:
    struct link
    {
        esp_loader_port_t base;
        esp_board* owner;
    };

    void do_read(std::uint32_t at, std::uint8_t* into, std::uint32_t size,
                 const progress& tell) override
    {
        for (std::uint32_t done = 0; done < size;)
        {
            const std::uint32_t part = std::min(read_part, size - done);
            esp_loader_error_t result = ESP_LOADER_ERROR_FAIL;
            for (int attempt = 0; attempt < attempts; ++attempt)
            {
                result = esp_loader_flash_read(&loader_, into + done, at + done,
                                               part);
                // After a wrong sum the chip waits for the next command, after
                // anything else there is no telling.
                if (result != ESP_LOADER_ERROR_INVALID_MD5)
                    break;
            }
            check(result, "read the flash memory");
            done += part;
            tell(done, size);
        }
    }

    void do_erase(std::uint32_t at, std::uint32_t size,
                  const progress& tell) override
    {
        for (std::uint32_t done = 0; done < size;)
        {
            const std::uint32_t part = std::min(erase_part, size - done);
            check(esp_loader_flash_erase_region(&loader_, at + done, part),
                  "erase the flash memory");
            done += part;
            if (tell)
                tell(done, size);
        }
    }

    void do_write(std::uint32_t at, const std::vector<std::uint8_t>& data,
                  const progress& tell) override
    {
        const auto size = static_cast<std::uint32_t>(data.size());
        esp_loader_flash_cfg_t job{};
        job.offset = at;
        job.image_size = size;
        job.block_size = write_part;
        check(esp_loader_flash_start(&loader_, &job), "erase the flash memory");
        for (std::uint32_t done = 0; done < size;)
        {
            const std::uint32_t part = std::min(write_part, size - done);
            check(esp_loader_flash_write(&loader_, &job, data.data() + done,
                                         part),
                  "write the flash memory");
            done += part;
            tell(done, size);
        }
        check(esp_loader_flash_finish(&loader_, &job), "compare the checksums");
    }

    esp_loader_error_t try_to_connect()
    {
        // The chip's own start-up program comes first: one in secure download
        // mode says who it is, and takes no helper program.
        loader_ = {};
        esp_loader_error_t result =
            esp_loader_init_serial(&loader_, &link_.base);
        // ESP_LOADER_CONNECT_DEFAULT, which C++17 can't read.
        esp_loader_connect_args_t arguments{};
        arguments.sync_timeout = 100;
        arguments.trials = 10;
        if (result == ESP_LOADER_SUCCESS)
            result = esp_loader_connect(&loader_, &arguments);
        if (result == ESP_LOADER_SUCCESS)
            result = esp_loader_get_security_state(&loader_, &security_);
        if (result == ESP_LOADER_SUCCESS && !security_.secure_download_mode)
            result = esp_loader_connect_with_stub(&loader_, &arguments);
        // What the caller's port threw goes on from here, and is not tried
        // again.
        rethrow();
        return result;
    }

    void identify()
    {
        info_.chip = name_of(esp_loader_get_target(&loader_));
        info_.secured = security_.flash_encryption ||
                        security_.secure_boot_v1 || security_.secure_boot_v2 ||
                        security_.secure_download_mode;
        if (security_.secure_download_mode)
            return;
        check(esp_loader_flash_detect_size(&loader_, &info_.flash_size),
              "read the size of the flash memory");
        std::array<std::uint8_t, 6> mac{};
        const esp_loader_error_t result =
            esp_loader_read_mac(&loader_, mac.data());
        if (result == ESP_LOADER_ERROR_UNSUPPORTED_CHIP)
            return;
        check(result, "read the MAC address");
        info_.mac = mac;
    }

    void rethrow()
    {
        if (thrown_)
            std::rethrow_exception(std::exchange(thrown_, nullptr));
    }

    void check(esp_loader_error_t result, const char* doing)
    {
        rethrow();
        problem what = problem::bad_answer;
        switch (result)
        {
        case ESP_LOADER_SUCCESS:
            return;
        case ESP_LOADER_ERROR_TIMEOUT:
            what = problem::no_answer;
            break;
        case ESP_LOADER_ERROR_INVALID_MD5:
            what = problem::verify_failed;
            break;
        case ESP_LOADER_ERROR_IMAGE_SIZE:
            what = problem::bad_range;
            break;
        case ESP_LOADER_ERROR_INVALID_TARGET:
        case ESP_LOADER_ERROR_UNSUPPORTED_CHIP:
            what = problem::unknown_chip;
            break;
        case ESP_LOADER_ERROR_UNSUPPORTED_FUNC:
            what = problem::unsupported;
            break;
        case ESP_LOADER_ERROR_FLASH_AREA_PROTECTED:
            what = problem::secured;
            break;
        default:
            break;
        }
        throw flash_error(
            what, "An error occurred during this step: " + std::string(doing) +
                      " (error " + std::to_string(static_cast<int>(result)) +
                      ").");
    }

    /// The C code writes a message in small pieces, and they go out together
    /// when it starts to wait for the answer.
    void flush()
    {
        if (waiting_.empty())
            return;
        std::vector<std::uint8_t> out;
        out.swap(waiting_);
        port_.write(out.data(), out.size());
    }

    void enter_bootloader()
    {
        // The second connection of one try finds the chip where it is.
        if (!std::exchange(reset_done_, true))
        {
            // DTR on is boot pin low, RTS on is reset.
            if (reset_ == reset_kind::lines)
                port_.set_lines({step(false, false), step(false, true, 100),
                                 step(true, false, 50), step(false, false)});
            else if (reset_ == reset_kind::usb_inside)
            {
                auto steps = lines_off();
                steps.insert(steps.end(),
                             {step(true, false, 100), step(true, true),
                              step(false, true, 100), step(false, false)});
                port_.set_lines(steps);
                pause(port_, usb_gone);
                port_.reopen(usb_back);
            }
        }
        waiting_.clear();
        reader_.discard();
    }

    static esp_board& self(esp_loader_port_t* from)
    {
        // The base is the first member, so the addresses are the same.
        return *reinterpret_cast<link*>(from)->owner;
    }

    /// Runs `work` for the C code, and keeps what it throws.
    template <class Work>
    static esp_loader_error_t guarded(esp_loader_port_t* from, const Work& work)
    {
        esp_board& me = self(from);
        if (me.thrown_)
            return ESP_LOADER_ERROR_FAIL;
        try
        {
            return work(me);
        }
        catch (...)
        {
            me.thrown_ = std::current_exception();
            return ESP_LOADER_ERROR_FAIL;
        }
    }

    static void on_enter(esp_loader_port_t* from)
    {
        guarded(from,
                [](esp_board& me)
                {
                    me.enter_bootloader();
                    return ESP_LOADER_SUCCESS;
                });
    }
    static void on_reset(esp_loader_port_t*) {}
    static void on_timer(esp_loader_port_t* from, std::uint32_t ms)
    {
        self(from).time_.start(milliseconds{ms});
    }
    static std::uint32_t on_remaining(esp_loader_port_t* from)
    {
        return static_cast<std::uint32_t>(self(from).time_.left().count());
    }
    static void on_delay(esp_loader_port_t* from, std::uint32_t ms)
    {
        guarded(from,
                [ms](esp_board& me)
                {
                    me.flush();
                    pause(me.port_, milliseconds{ms});
                    return ESP_LOADER_SUCCESS;
                });
    }
    static esp_loader_error_t on_rate(esp_loader_port_t* from,
                                      std::uint32_t rate)
    {
        return guarded(from,
                       [rate](esp_board& me)
                       {
                           me.flush();
                           me.port_.set_speed(rate);
                           return ESP_LOADER_SUCCESS;
                       });
    }
    static esp_loader_error_t on_write(esp_loader_port_t* from,
                                       const std::uint8_t* data,
                                       std::uint16_t size, std::uint32_t)
    {
        return guarded(from,
                       [&](esp_board& me)
                       {
                           me.waiting_.insert(me.waiting_.end(), data,
                                              data + size);
                           return ESP_LOADER_SUCCESS;
                       });
    }
    static esp_loader_error_t on_read(esp_loader_port_t* from,
                                      std::uint8_t* data, std::uint16_t size,
                                      std::uint32_t)
    {
        return guarded(from,
                       [&](esp_board& me)
                       {
                           me.flush();
                           for (std::uint16_t at = 0; at < size; ++at)
                               if (!me.reader_.next(data[at], me.time_))
                                   return ESP_LOADER_ERROR_TIMEOUT;
                           return ESP_LOADER_SUCCESS;
                       });
    }

    static const esp_loader_port_ops_t operations;

    port& port_;
    reader reader_;
    link link_;
    esp_loader_t loader_{};
    esp_loader_security_state_t security_{};
    reset_kind reset_ = reset_kind::lines;
    bool reset_done_ = false;
    std::vector<std::uint8_t> waiting_;
    patience time_;
    std::exception_ptr thrown_;
};

// What is not set is not for a serial port.
const esp_loader_port_ops_t esp_board::operations = []
{
    esp_loader_port_ops_t out{};
    out.enter_bootloader = &esp_board::on_enter;
    out.reset_target = &esp_board::on_reset;
    out.start_timer = &esp_board::on_timer;
    out.remaining_time = &esp_board::on_remaining;
    out.delay_ms = &esp_board::on_delay;
    out.change_transmission_rate = &esp_board::on_rate;
    out.write = &esp_board::on_write;
    out.read = &esp_board::on_read;
    return out;
}();

} // namespace

std::unique_ptr<board> connect_esp(port& through,
                                   const connect_options& options)
{
    auto made = std::make_unique<esp_board>(through);
    made->connect(options);
    return made;
}

} // namespace board_flasher
