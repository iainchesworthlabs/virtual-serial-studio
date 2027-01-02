// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause

#include "simulated_chip.hpp"

#include <md5_hash.h>

#include <algorithm>
#include <deque>
#include <map>
#include <utility>

namespace board_flasher
{
namespace
{

using bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t start_speed = 115200;
constexpr std::uint32_t sector = 4096;

void put32(bytes& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

std::uint32_t get32(const bytes& from, std::size_t at)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4 && at + i < from.size(); ++i)
        value |= std::uint32_t{from[at + i]} << (8 * i);
    return value;
}

std::uint8_t size_code(std::uint32_t size)
{
    std::uint8_t code = 0;
    while ((1ULL << (code + 1)) <= size)
        ++code;
    return code;
}

/// What both families share: the two speeds and the flash memory.
class chip_base : public simulated_chip
{
public:
    explicit chip_base(std::uint32_t flash_size)
    {
        flash_.assign(flash_size, 0xFF);
    }

    void receive(const std::uint8_t* data, std::size_t size) override
    {
        if (faults.silent || !listening_)
            return;
        if (computer_speed_ != speed_)
            return; // nothing of it is understood
        in_.insert(in_.end(), data, data + size);
        work();
    }

    void set_speed(std::uint32_t baud) override { computer_speed_ = baud; }

    std::vector<std::uint8_t> take_output() override
    {
        if (away_)
            return {};
        // A program takes a moment to start, so its first line comes after
        // whatever the computer did right after the restart.
        if (std::exchange(starting_, false))
            say(bytes(program_text.begin(), program_text.end()), speed_);
        return simulated_chip::take_output();
    }

protected:
    virtual void work() = 0;

    void say(const bytes& data, std::uint32_t at_speed)
    {
        if (faults.silent)
            return;
        for (const std::uint8_t each : data)
            output_.push_back(at_speed == computer_speed_
                                  ? each
                                  : static_cast<std::uint8_t>(each ^ 0x5A));
    }
    void start_program()
    {
        listening_ = false;
        in_.clear();
        speed_ = start_speed;
        starting_ = true;
    }

    std::uint32_t round(std::uint32_t at) const
    {
        return at % static_cast<std::uint32_t>(flash_.size());
    }
    void erase(std::uint32_t at, std::uint32_t size)
    {
        for (std::uint32_t i = 0; i < size; ++i)
            flash_[round(at + i)] = 0xFF;
    }
    /// As flash memory does, it only turns ones into zeros.
    void program(std::uint32_t at, const std::uint8_t* data, std::size_t size)
    {
        for (std::size_t i = 0; i < size; ++i)
        {
            const std::uint32_t where =
                round(at + static_cast<std::uint32_t>(i));
            flash_[where] = static_cast<std::uint8_t>(flash_[where] & data[i]);
            if (faults.bad_cell && *faults.bad_cell == where)
                flash_[where] = static_cast<std::uint8_t>(~data[i]);
        }
    }
    bool damage_this_read()
    {
        if (faults.damaged_reads == 0)
            return false;
        --faults.damaged_reads;
        return true;
    }

    bytes in_;
    bool listening_ = false;
    bool starting_ = false;
    std::uint32_t speed_ = start_speed;
    std::uint32_t computer_speed_ = start_speed;
};

// ---------------------------------------------------------------------------
// ESP32
// ---------------------------------------------------------------------------

class esp_chip final : public chip_base
{
public:
    esp_chip(bool s3, std::uint32_t flash_size,
             const std::array<std::uint8_t, 6>& mac)
        : chip_base(flash_size), number_(s3 ? 9U : 13U)
    {
        const std::uint32_t fuses = s3 ? 0x60007000U : 0x600B0800U;
        const std::uint32_t spi = s3 ? 0x60002000U : 0x60003000U;
        registers_[fuses + 0x44] = std::uint32_t{mac[2]} << 24 |
                                   std::uint32_t{mac[3]} << 16 |
                                   std::uint32_t{mac[4]} << 8 | mac[5];
        registers_[fuses + 0x48] = std::uint32_t{mac[0]} << 8 | mac[1];
        spi_command_ = spi;
        spi_data_ = spi + 0x58;
    }

    void set_lines(bool dtr, bool rts) override
    {
        if (usb_inside)
        {
            if (rts && !dtr && !reset_)
            {
                start(boot_flag_);
                away_ = true;
            }
            if (!rts)
                boot_flag_ = dtr;
            reset_ = rts && !dtr;
            return;
        }
        // DTR on pulls the boot pin down, RTS on holds the chip in reset.
        if (!rts && reset_)
            start(dtr);
        reset_ = rts;
    }

    void power_cycle() override { start(hold_boot_button); }

private:
    enum : std::uint8_t
    {
        flash_begin = 0x02,
        flash_data = 0x03,
        flash_end = 0x04,
        mem_begin = 0x05,
        mem_end = 0x06,
        mem_data = 0x07,
        sync = 0x08,
        write_reg = 0x09,
        read_reg = 0x0A,
        set_params = 0x0B,
        attach = 0x0D,
        change_rate = 0x0F,
        flash_md5 = 0x13,
        security = 0x14,
        erase_all = 0xD0,
        erase_region = 0xD1,
        read_flash = 0xD2
    };

    void start(bool boot)
    {
        in_.clear();
        in_frame_ = false;
        helper_ = false;
        speed_ = start_speed;
        reading_.clear();
        listening_ = boot;
        if (!boot)
            start_program();
    }

    void work() override
    {
        bytes now;
        now.swap(in_);
        for (const std::uint8_t each : now)
        {
            if (each != 0xC0)
            {
                if (in_frame_)
                    frame_.push_back(each);
                continue;
            }
            if (in_frame_ && !frame_.empty())
            {
                bytes got = unstuffed(frame_);
                frame_.clear();
                in_frame_ = false;
                take(got);
            }
            else
                in_frame_ = true;
        }
    }

    static bytes unstuffed(const bytes& from)
    {
        bytes out;
        bool escaped = false;
        for (const std::uint8_t each : from)
        {
            if (escaped)
                out.push_back(each == 0xDC ? 0xC0 : 0xDB);
            else if (each != 0xDB)
                out.push_back(each);
            escaped = !escaped && each == 0xDB;
        }
        if (escaped)
            out.push_back(0xDB);
        return out;
    }

    void send_frame(const bytes& data)
    {
        bytes out{0xC0};
        for (const std::uint8_t each : data)
        {
            if (each == 0xC0)
                out.insert(out.end(), {0xDB, 0xDC});
            else if (each == 0xDB)
                out.insert(out.end(), {0xDB, 0xDD});
            else
                out.push_back(each);
        }
        out.push_back(0xC0);
        say(out, speed_);
    }

    void answer(std::uint8_t code, std::uint32_t value = 0,
                const bytes& data = {}, std::uint8_t error = 0)
    {
        bytes out{1, code};
        // The ROM of these chips sends two more bytes after the status.
        const std::size_t size = data.size() + (helper_ ? 2 : 4);
        out.push_back(static_cast<std::uint8_t>(size));
        out.push_back(static_cast<std::uint8_t>(size >> 8));
        put32(out, value);
        out.insert(out.end(), data.begin(), data.end());
        out.push_back(error == 0 ? 0 : 1);
        out.push_back(error);
        if (!helper_)
            out.insert(out.end(), {0, 0});
        send_frame(out);
    }

    static bytes md5(const std::uint8_t* data, std::size_t size)
    {
        MD5Context state;
        MD5Init(&state);
        MD5Update(&state, data, static_cast<unsigned>(size));
        bytes out(16);
        MD5Final(out.data(), &state);
        return out;
    }

    bool in_flash(std::uint32_t at, std::uint32_t size) const
    {
        return std::uint64_t{at} + size <= flash_.size();
    }

    void take(const bytes& got)
    {
        // While it sends its flash memory the helper takes only the count of
        // what has arrived.
        if (!reading_.empty())
        {
            reading_.pop_front();
            if (!reading_.empty())
                send_frame(reading_.front());
            if (reading_.size() == 1)
                reading_.clear();
            return;
        }
        if (got.size() < 8 || got[0] != 0)
            return;
        const std::uint8_t code = got[1];
        const bytes data(got.begin() + 8, got.end());
        switch (code)
        {
        case sync:
            for (int i = 0; i < 8; ++i)
                answer(code);
            break;
        case security:
        {
            bytes out;
            put32(out, 0);
            out.push_back(faults.secured ? 1 : 0);
            out.insert(out.end(), 7, 0);
            put32(out, number_);
            put32(out, 0);
            answer(code, 0, out);
            break;
        }
        case read_reg:
            answer(code, registers_[get32(data, 0)]);
            break;
        case write_reg:
            registers_[get32(data, 0)] = get32(data, 4);
            if (get32(data, 0) == spi_command_)
            {
                // The only flash command that is used: read the ID.
                registers_[spi_command_] = 0;
                registers_[spi_data_] =
                    std::uint32_t{
                        size_code(static_cast<std::uint32_t>(flash_.size()))}
                        << 16 |
                    0x40EF;
            }
            answer(code);
            break;
        case mem_begin:
        case mem_data:
        case attach:
        case set_params:
            answer(code);
            break;
        case mem_end:
            answer(code);
            helper_ = true;
            send_frame({'O', 'H', 'A', 'I'});
            break;
        case change_rate:
            answer(code);
            speed_ = get32(data, 0);
            break;
        case flash_begin:
            write_at_ = get32(data, 12);
            write_part_ = get32(data, 8);
            if (!in_flash(write_at_, get32(data, 0)))
            {
                answer(code, 0, {}, 0xC4);
                break;
            }
            erase(write_at_, (get32(data, 0) + sector - 1) / sector * sector);
            answer(code);
            break;
        case flash_data:
        {
            std::uint8_t sum = 0xEF;
            for (std::size_t i = 16; i < data.size(); ++i)
                sum ^= data[i];
            if (data.size() != 16 + get32(data, 0) || sum != get32(got, 4))
            {
                answer(code, 0, {}, 0xC1);
                break;
            }
            program(write_at_ + get32(data, 4) * write_part_, data.data() + 16,
                    data.size() - 16);
            answer(code);
            break;
        }
        case flash_end:
            answer(code);
            break;
        case flash_md5:
            answer(code, 0,
                   md5(flash_.data() + get32(data, 0), get32(data, 4)));
            break;
        case erase_all:
            erase(0, static_cast<std::uint32_t>(flash_.size()));
            answer(code);
            break;
        case erase_region:
            erase(get32(data, 0), get32(data, 4));
            answer(code);
            break;
        case read_flash:
            start_reading(get32(data, 0), get32(data, 4), get32(data, 8));
            break;
        default:
            answer(code, 0, {}, 0xFF);
        }
    }

    void start_reading(std::uint32_t at, std::uint32_t size, std::uint32_t part)
    {
        if (!helper_ || part == 0 || !in_flash(at, size))
        {
            answer(read_flash, 0, {}, 0xC4);
            return;
        }
        answer(read_flash);
        for (std::uint32_t done = 0; done < size; done += part)
        {
            const auto from = flash_.begin() + at + done;
            reading_.emplace_back(from, from + std::min(part, size - done));
        }
        const bytes sum = md5(flash_.data() + at, size);
        if (damage_this_read())
            reading_.front().front() ^= 1;
        reading_.push_back(sum);
        send_frame(reading_.front());
    }

    std::uint32_t number_;
    std::map<std::uint32_t, std::uint32_t> registers_;
    std::uint32_t spi_command_ = 0;
    std::uint32_t spi_data_ = 0;
    bool reset_ = false;
    bool boot_flag_ = false;
    bool helper_ = false;
    bool in_frame_ = false;
    bytes frame_;
    /// The parts that are still to be sent, and the sum.
    std::deque<bytes> reading_;
    std::uint32_t write_at_ = 0;
    std::uint32_t write_part_ = 0;
};

// ---------------------------------------------------------------------------
// Beken
// ---------------------------------------------------------------------------

std::uint32_t crc_step(std::uint32_t crc, std::uint8_t value)
{
    crc ^= value;
    for (int bit = 0; bit < 8; ++bit)
        crc = (crc >> 1) ^ (0xEDB88320 & (0U - (crc & 1U)));
    return crc;
}

class beken_chip final : public chip_base
{
public:
    beken_chip(bool n, std::uint32_t flash_size) : chip_base(flash_size), n_(n)
    {
    }

    void set_lines(bool, bool rts) override
    {
        if (!rts && reset_)
            power_cycle();
        if (rts)
            listening_ = false;
        reset_ = rts;
    }

    void power_cycle() override
    {
        in_.clear();
        speed_ = start_speed;
        status_ = 0x407C;
        locked_ = false;
        listening_ = true;
    }

private:
    void work() override
    {
        const std::array<std::uint8_t, 3> mark{0x01, 0xE0, 0xFC};
        for (;;)
        {
            const auto at =
                std::search(in_.begin(), in_.end(), mark.begin(), mark.end());
            if (at == in_.end())
            {
                // The start of a command can be at the end.
                if (in_.size() > 2)
                    in_.erase(in_.begin(), in_.end() - 2);
                return;
            }
            in_.erase(in_.begin(), at);
            const bool is_long =
                in_.size() >= 5 && in_[3] == 0xFF && in_[4] == 0xF4;
            const std::size_t head = is_long ? 7 : 4;
            if (in_.size() < head || (in_.size() < 5 && in_[3] == 0xFF))
                return;
            const std::size_t size =
                is_long ? in_[5] | std::size_t{in_[6]} << 8 : in_[3];
            if (in_.size() < head + size)
                return;
            const bytes body(in_.begin() + static_cast<std::ptrdiff_t>(head),
                             in_.begin() +
                                 static_cast<std::ptrdiff_t>(head + size));
            in_.erase(in_.begin(),
                      in_.begin() + static_cast<std::ptrdiff_t>(head + size));
            if (!body.empty())
                take(body.front(), bytes(body.begin() + 1, body.end()),
                     is_long);
            if (!listening_)
                return;
        }
    }

    void answer(std::uint8_t code, const bytes& data, bool is_long,
                std::uint32_t at_speed)
    {
        bytes out{0x04, 0x0E};
        const std::size_t size = data.size() + 1;
        if (is_long)
            out.insert(out.end(), {0xFF, 0x01, 0xE0, 0xFC, 0xF4,
                                   static_cast<std::uint8_t>(size),
                                   static_cast<std::uint8_t>(size >> 8)});
        else
            out.insert(out.end(),
                       {static_cast<std::uint8_t>(size + 3), 0x01, 0xE0, 0xFC});
        out.push_back(code);
        out.insert(out.end(), data.begin(), data.end());
        say(out, at_speed);
    }
    void answer(std::uint8_t code, const bytes& data, bool is_long)
    {
        answer(code, data, is_long, speed_);
    }

    /// The BK7231T keeps its start-up program from being written at its plain
    /// address, but not at the same place one flash size further on.
    bool may_change(std::uint32_t at) const
    {
        if (n_)
            return (status_ & 0x407C) == 0;
        return !locked_ && at >= 0x11000;
    }

    void take(std::uint8_t code, const bytes& data, bool is_long)
    {
        if (!is_long)
            take_short(code, data);
        else
            take_long(code, data);
    }

    void take_short(std::uint8_t code, const bytes& data)
    {
        switch (code)
        {
        case 0x00:
            locked_ = false;
            answer(0x01, {0}, false);
            break;
        case 0x03:
            if (n_)
            {
                bytes out = data;
                put32(out, 0x7231C);
                answer(code, out, false);
            }
            break;
        case 0x0E:
            start_program();
            break;
        case 0x0F:
            // The answer comes at the new speed.
            speed_ = get32(data, 0);
            late_ = data;
            break;
        case 0x10:
        {
            std::uint32_t crc = 0xFFFFFFFF;
            const std::uint32_t end = get32(data, 4) + (n_ ? 1 : 0);
            for (std::uint32_t at = get32(data, 0); at < end; ++at)
                crc = crc_step(crc, flash_[round(at)]);
            locked_ = !n_;
            bytes out;
            put32(out, crc);
            answer(code, out, false);
            break;
        }
        default:
            break;
        }
    }

    void take_long(std::uint8_t code, const bytes& data)
    {
        const std::uint32_t at = get32(data, 0);
        bytes out{0};
        switch (code)
        {
        case 0x07:
            put32(out, at);
            if (!may_change(at))
                out[0] = 1;
            else
                program(at, data.data() + 4, data.size() - 4);
            break;
        case 0x09:
            put32(out, at);
            for (std::uint32_t i = 0; i < sector; ++i)
                out.push_back(!n_ && at < 0x11000 ? 0 : flash_[round(at + i)]);
            if (damage_this_read())
                out.back() ^= 1;
            break;
        case 0x0C:
            out.push_back(data[0]);
            out.push_back(static_cast<std::uint8_t>(
                data[0] == 0x35 ? status_ >> 8 : status_));
            break;
        case 0x0D:
            out.insert(out.end(), data.begin(), data.end());
            status_ = static_cast<std::uint16_t>(
                data[1] | (data.size() > 2 ? data[2] << 8 : status_ & 0xFF00));
            break;
        case 0x0E:
            if (!n_)
                return;
            out.insert(out.end(),
                       {0, 0xC8, 0x65,
                        size_code(static_cast<std::uint32_t>(flash_.size()))});
            break;
        case 0x0F:
        {
            out.insert(out.end(), data.begin(), data.end());
            const std::uint32_t where = get32(data, 1);
            if (may_change(where))
                erase(where, data[0] == 0xD8 ? 65536 : sector);
            break;
        }
        default:
            return;
        }
        answer(code, out, true);
    }

public:
    void set_speed(std::uint32_t baud) override
    {
        chip_base::set_speed(baud);
        if (!late_.empty())
            answer(0x0F, std::exchange(late_, {}), false);
    }

private:
    bool n_;
    bool reset_ = false;
    /// The BK7231T after it has made a sum.
    bool locked_ = false;
    std::uint16_t status_ = 0x407C;
    /// The answer to a change of speed.
    bytes late_;
};

} // namespace

std::unique_ptr<simulated_chip>
simulated_chip::make(simulated_kind kind, std::uint32_t flash_size,
                     const std::array<std::uint8_t, 6>& mac)
{
    switch (kind)
    {
    case simulated_kind::esp32_s3:
    case simulated_kind::esp32_c6:
        return std::make_unique<esp_chip>(kind == simulated_kind::esp32_s3,
                                          flash_size, mac);
    default:
        return std::make_unique<beken_chip>(kind == simulated_kind::bk7231n,
                                            flash_size);
    }
}

std::vector<std::uint8_t> simulated_chip::take_output()
{
    return std::exchange(output_, {});
}

std::size_t simulated_port::read(std::uint8_t* into, std::size_t size,
                                 milliseconds)
{
    const bytes more = chip_.take_output();
    waiting_.insert(waiting_.end(), more.begin(), more.end());
    const std::size_t count = std::min(size, waiting_.size());
    std::copy_n(waiting_.begin(), count, into);
    waiting_.erase(waiting_.begin(),
                   waiting_.begin() + static_cast<std::ptrdiff_t>(count));
    return count;
}

void simulated_port::write(const std::uint8_t* data, std::size_t size)
{
    chip_.receive(data, size);
}

void simulated_port::discard_input()
{
    chip_.take_output();
    waiting_.clear();
}

void simulated_port::set_speed(std::uint32_t baud)
{
    chip_.set_speed(baud);
}

void simulated_port::set_lines(const std::vector<line_step>& steps)
{
    for (const line_step& each : steps)
    {
        // One after the other, as a computer does it.
        if (each.dtr)
            chip_.set_lines(dtr_ = *each.dtr, rts_);
        if (each.rts)
            chip_.set_lines(dtr_, rts_ = *each.rts);
    }
}

void simulated_port::reopen(milliseconds)
{
    if (!chip_.usb_inside)
        return;
    chip_.open_lines();
    dtr_ = true;
    rts_ = true;
}

} // namespace board_flasher
