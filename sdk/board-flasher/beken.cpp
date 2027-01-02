// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// The Beken BK7231N and BK7231T.  The messages were learned from bk7231tools
// by Kuba Szczodrzynski and others (MIT licence), and written again here.
//
// A command is `01 E0 FC size code data`, or `01 E0 FC FF F4 size size code
// data` when it is a long one.  The size counts the code.  An answer has
// `04 0E` in front, and its short size counts `01 E0 FC` too.

#include "chips.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>

namespace board_flasher
{
namespace
{

using bytes = std::vector<std::uint8_t>;

enum : std::uint8_t
{
    link_check = 0x00,
    link_answer = 0x01,
    read_register = 0x03,
    reboot = 0x0E,
    set_rate = 0x0F,
    check_crc = 0x10
};
enum : std::uint8_t
{
    flash_write_4k = 0x07,
    flash_read_4k = 0x09,
    flash_read_status = 0x0C,
    flash_write_status = 0x0D,
    flash_read_id = 0x0E,
    flash_erase = 0x0F
};

constexpr std::uint32_t sector = 4096;
constexpr std::uint32_t block = 65536;
/// Where the program starts.  What is below is the start-up program.
constexpr std::uint32_t program_start = 0x11000;
constexpr std::uint32_t id_bk7231n = 0x7231C;
constexpr int attempts = 5;

struct known_boot
{
    std::uint32_t crc;
    bool rom;
};
/// The CRC of the first 256 bytes (257 for the BK7231N, whose ROM counts the
/// end in) of the start-up programs that have been seen.
constexpr std::array<known_boot, 6> known_boots{{{0xE14191BA, true},
                                                 {0x9B49BF9C, true},
                                                 {0xC1ECA871, false},
                                                 {0x4B31E44D, false},
                                                 {0xBA54C1B8, false},
                                                 {0xE5CBC953, false}}};

/// Flash memories with a status register of one byte.  The others that are
/// used with this chip have two.
constexpr std::array<std::uint32_t, 12> one_byte_status{
    0x1C3113, 0x1C4116, 0x1C7015, 0x1C7016, 0x514013, 0x514014,
    0x5E4014, 0x854215, 0xC84013, 0xC84016, 0xE04013, 0xE04014};
constexpr std::array<std::uint32_t, 23> two_byte_status{
    0x0B4014, 0x0B4015, 0x0B4016, 0x0B4017, 0x0B6017, 0x0E4016,
    0x204016, 0x852015, 0x856013, 0x856014, 0x856016, 0x856017,
    0xC22314, 0xC22315, 0xC84014, 0xC84015, 0xC86515, 0xC86516,
    0xC86517, 0xCD6014, 0xEB6015, 0xEF4016, 0xEF4018};
/// The bits of the status register that protect parts of the flash memory.
constexpr std::uint16_t protect_bits = 0x407C;

void put32(bytes& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

std::uint32_t get32(const bytes& from, std::size_t at)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i)
        value |= std::uint32_t{from.at(at + i)} << (8 * i);
    return value;
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size)
{
    std::uint32_t crc = 0xFFFFFFFF;
    for (std::size_t i = 0; i < size; ++i)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320 & (0U - (crc & 1U)));
    }
    return ~crc;
}

class beken_board final : public board
{
public:
    explicit beken_board(port& through) : port_(through), reader_(through) {}

    void connect(const connect_options& options)
    {
        info_.kind = family::beken;
        info_.sector_size = sector;
        link(options);
        identify();
    }

    void set_speed(std::uint32_t baud) override
    {
        // The chip changes this long after the command, and the port in the
        // middle of it.
        constexpr std::uint8_t chip_waits = 60;
        constexpr milliseconds port_waits{20};
        bytes wanted;
        put32(wanted, baud);
        wanted.push_back(chip_waits);
        reader_.discard();
        send(set_rate, wanted, false);
        pause(port_, port_waits);
        port_.set_speed(baud);
        const auto echo = receive(set_rate, false, milliseconds{1000});
        if (!echo || *echo != wanted)
            throw flash_error(problem::refused,
                              "The chip did not change its speed.");
    }

    bool restart(std::uint32_t program_baud) override
    {
        send(reboot, {0xA5}, false);
        port_.set_speed(program_baud);
        return true;
    }

private:
    void do_read(std::uint32_t at, std::uint8_t* into, std::uint32_t size,
                 const progress& tell) override
    {
        for (std::uint32_t done = 0; done < size;)
        {
            const bytes part = checked_sector(at + done);
            std::copy(part.begin(), part.end(), into + done);
            done += sector;
            tell(done, size);
        }
    }

    void do_erase(std::uint32_t at, std::uint32_t size,
                  const progress& tell) override
    {
        unprotect();
        std::uint32_t done = 0;
        while (done < size)
        {
            const bool big = (at + done) % block == 0 && size - done >= block;
            const std::uint32_t part = big ? block : sector;
            again(
                [&]
                {
                    erase_part(at + done, big);
                    const bytes blank(part, 0xFF);
                    if (range_crc(at + done, at + done + part) !=
                        crc32(blank.data(), blank.size()))
                        throw flash_error(
                            problem::verify_failed,
                            "The flash memory is not erased. It is "
                            "possibly protected.");
                });
            done += part;
            if (tell)
                tell(done, size);
        }
    }

    void do_write(std::uint32_t at, const bytes& data,
                  const progress& tell) override
    {
        const auto size = static_cast<std::uint32_t>(data.size());
        unprotect();
        for (std::uint32_t done = 0; done < size; done += sector)
        {
            const std::uint8_t* const part = data.data() + done;
            const bool blank =
                std::all_of(part, part + sector,
                            [](std::uint8_t each) { return each == 0xFF; });
            again(
                [&]
                {
                    erase_part(at + done, false);
                    if (!blank)
                        write_sector(at + done, part);
                    if (range_crc(at + done, at + done + sector) !=
                        crc32(part, sector))
                        throw flash_error(
                            problem::verify_failed,
                            "The data in the flash memory is not the "
                            "data that was sent.");
                });
            tell(done + sector, size);
        }
    }

    /// The chip listens for a moment after it starts, so it is asked again and
    /// again while it does.
    void link(const connect_options& options)
    {
        constexpr milliseconds answer_time{5};
        constexpr milliseconds hold_reset{200};
        constexpr int asks_at_once = 3;
        bytes asking;
        for (int i = 0; i < asks_at_once; ++i)
            asking.insert(asking.end(), {0x01, 0xE0, 0xFC, 0x01, link_check});

        const bool lines = options.reset == reset_kind::lines;
        const bool forever = options.timeout.count() <= 0;
        patience time(options.timeout);
        patience in_reset(hold_reset);
        bool holding = false;
        if (lines)
        {
            hold(true);
            holding = true;
        }
        bool linked = false;
        while (!linked && (forever || time.left().count() > 0))
        {
            if (holding && in_reset.left().count() <= 0)
            {
                hold(false);
                holding = false;
            }
            port_.write(asking.data(), asking.size());
            const auto answer = receive(link_answer, false, answer_time);
            linked = answer && answer->size() == 1 && answer->front() == 0;
            if (!linked)
            {
                time.spend(answer_time);
                in_reset.spend(answer_time);
            }
        }
        if (holding)
            hold(false);
        if (!linked)
            throw flash_error(problem::no_answer, "The chip did not respond.");
        settle();
    }

    /// The lines are on together: RTS pulls the reset pin down, and DTR does
    /// nothing on a board that is wired for these chips.
    void hold(bool in_reset)
    {
        line_step step;
        step.dtr = in_reset;
        step.rts = in_reset;
        port_.set_lines({step});
    }

    /// Until the answers to the questions that are still on their way are in.
    void settle()
    {
        for (patience quiet(milliseconds{50});;)
        {
            std::uint8_t ignored = 0;
            if (!reader_.next(ignored, quiet))
                return;
            quiet.start(milliseconds{50});
        }
    }

    void identify()
    {
        // The flash size is not known yet, so nothing goes around the end.
        const std::uint32_t boot_crc = crc_of(0, 256);
        const auto known = std::find_if(known_boots.begin(), known_boots.end(),
                                        [&](const known_boot& each)
                                        { return each.crc == boot_crc; });
        info_.boot_known = known != known_boots.end();
        if (info_.boot_known)
            rom_ = known->rom;
        else
        {
            // The ROM counts the end of a range in, the others don't.
            const bytes sample = read_sector(program_start);
            const std::uint32_t seen =
                crc_of(program_start, program_start + 256);
            rom_ = seen == crc32(sample.data(), 257);
            if (!rom_ && seen != crc32(sample.data(), 256))
                throw flash_error(problem::bad_answer,
                                  "The checksum from the chip is not correct "
                                  "for its data.");
        }
        if (!rom_)
        {
            // Before the first write, and after every sum.
            relink();
            info_.chip = "BK7231T";
            info_.write_from = program_start;
            info_.flash_size = size_by_wrapping();
            return;
        }
        bytes address;
        put32(address, 0x800000);
        const bytes answer = ask(read_register, address, read_register, false);
        if (answer.size() != 8)
            throw flash_error(problem::bad_answer,
                              "The chip did not give its chip number.");
        const std::uint32_t id = get32(answer, 4);
        if (id != id_bk7231n)
            throw flash_error(problem::unknown_chip,
                              "This is a Beken chip, but it is not a "
                              "BK7231N or a BK7231T.");
        info_.chip = "BK7231N";

        bytes question;
        put32(question, 0x9F);
        const bytes flash = ask(flash_read_id, question, flash_read_id, true);
        // Status, nothing, then maker, type and size.
        if (flash.size() != 5 || flash[4] < 16 || flash[4] > 26)
            throw flash_error(problem::bad_answer,
                              "The chip did not give the size of its "
                              "flash memory.");
        flash_id_ = std::uint32_t{flash[2]} << 16 |
                    std::uint32_t{flash[3]} << 8 | flash[4];
        info_.flash_size = 1U << flash[4];
    }

    /// An address after the end goes round to the start, so a sector and the
    /// one a whole flash size further on are the same one.  A blank sector
    /// proves nothing: it is equal to every other blank one.
    std::uint32_t size_by_wrapping()
    {
        bytes sample;
        std::uint32_t at = program_start;
        for (; at < program_start + 32 * sector; at += sector)
        {
            sample = read_sector(at);
            if (std::any_of(sample.begin(), sample.end(), [&](std::uint8_t each)
                            { return each != sample.front(); }))
                break;
        }
        // Blank everywhere.  Every BK7231T that is known has 2 MiB.  Were
        // there more, a write would fail its check and harm nothing.
        if (at == program_start + 32 * sector)
            return 0x200000;
        for (const std::uint32_t size : {0x200000U, 0x400000U, 0x800000U})
            if (read_sector(size + at) == sample)
                return size;
        throw flash_error(problem::bad_answer,
                          "The chip did not give the size of its "
                          "flash memory.");
    }

    void unprotect()
    {
        if (!rom_ || unprotected_)
            return;
        const auto is_in = [this](const auto& list) {
            return std::find(list.begin(), list.end(), flash_id_) != list.end();
        };
        const bool one = is_in(one_byte_status);
        if (!one && !is_in(two_byte_status))
            throw flash_error(problem::unsupported,
                              "The type of flash memory in this chip is "
                              "unknown. The write protection cannot be "
                              "removed.");
        std::uint16_t status = read_status(one);
        if ((status & protect_bits) != 0)
        {
            status = static_cast<std::uint16_t>(status & ~protect_bits);
            bytes wanted{0x01, static_cast<std::uint8_t>(status)};
            if (!one)
                wanted.push_back(static_cast<std::uint8_t>(status >> 8));
            ask(flash_write_status, wanted, flash_write_status, true);
            if ((read_status(one) & protect_bits) != 0)
                throw flash_error(problem::refused,
                                  "The write protection of the flash memory "
                                  "stays on.");
        }
        unprotected_ = true;
    }

    std::uint16_t read_status(bool one)
    {
        const auto read = [this](std::uint8_t which)
        {
            const bytes answer =
                ask(flash_read_status, {which}, flash_read_status, true);
            if (answer.size() != 3 || answer[1] != which)
                throw flash_error(problem::bad_answer,
                                  "The chip did not give the status of its "
                                  "flash memory.");
            return answer[2];
        };
        std::uint16_t status = read(0x05);
        if (!one)
            status = static_cast<std::uint16_t>(status | read(0x35) << 8);
        return status;
    }

    /// Runs `work` again when the chip did not do it.
    template <class Work> void again(const Work& work)
    {
        for (int attempt = 1;; ++attempt)
        {
            try
            {
                work();
                return;
            }
            catch (const flash_error&)
            {
                if (attempt == attempts)
                    throw;
                reader_.discard();
            }
        }
    }

    bytes checked_sector(std::uint32_t at)
    {
        bytes out;
        again(
            [&]
            {
                out = read_sector(at);
                if (range_crc(at, at + sector) != crc32(out.data(), out.size()))
                    throw flash_error(problem::verify_failed,
                                      "The flash memory cannot be read.");
            });
        return out;
    }

    bytes read_sector(std::uint32_t at)
    {
        bytes where;
        put32(where, read_address(at));
        bytes answer = ask(flash_read_4k, where, flash_read_4k, true);
        if (answer.size() != 5 + sector || get32(answer, 1) != read_address(at))
            throw flash_error(problem::bad_answer,
                              "The chip sent an incorrect part of its flash "
                              "memory.");
        answer.erase(answer.begin(), answer.begin() + 5);
        return answer;
    }

    void erase_part(std::uint32_t at, bool big)
    {
        bytes what{static_cast<std::uint8_t>(big ? 0xD8 : 0x20)};
        put32(what, write_address(at));
        ask(flash_erase, what, flash_erase, true);
    }

    void write_sector(std::uint32_t at, const std::uint8_t* data)
    {
        bytes what;
        put32(what, write_address(at));
        what.insert(what.end(), data, data + sector);
        ask(flash_write_4k, what, flash_write_4k, true);
    }

    std::uint32_t range_crc(std::uint32_t from, std::uint32_t to)
    {
        const std::uint32_t sum = crc_of(from, to);
        relink();
        return sum;
    }

    std::uint32_t crc_of(std::uint32_t from, std::uint32_t to)
    {
        bytes range;
        put32(range, read_address(from));
        put32(range, read_address(rom_ ? to - 1 : to));
        const bytes answer = ask(check_crc, range, check_crc, false);
        if (answer.size() != 4)
            throw flash_error(problem::bad_answer,
                              "The chip did not give a checksum.");
        return ~get32(answer, 0);
    }

    /// The start-up program of the BK7231T protects the flash memory after a
    /// sum, and a link check is what takes that off.
    void relink()
    {
        if (!rom_)
            ask(link_check, {}, link_answer, false);
    }

    /// The chip does not give out its start-up program at the plain address,
    /// but it does one flash size further on, where the addresses start again.
    std::uint32_t read_address(std::uint32_t at) const
    {
        return at + info_.flash_size;
    }
    /// For a BK7231T the plain address, so that the chip itself refuses to
    /// write over its start-up program, whatever this library does.
    std::uint32_t write_address(std::uint32_t at) const
    {
        return rom_ ? read_address(at) : at;
    }

    void send(std::uint8_t code, const bytes& data, bool is_long)
    {
        bytes out{0x01, 0xE0, 0xFC};
        const std::size_t size = data.size() + 1;
        if (is_long)
            out.insert(out.end(), {0xFF, 0xF4, static_cast<std::uint8_t>(size),
                                   static_cast<std::uint8_t>(size >> 8)});
        else
            out.push_back(static_cast<std::uint8_t>(size));
        out.push_back(code);
        out.insert(out.end(), data.begin(), data.end());
        port_.write(out.data(), out.size());
    }

    /// Skips whatever else is on the line.
    std::optional<bytes> receive(std::uint8_t code, bool is_long,
                                 milliseconds longest)
    {
        patience time(longest);
        std::uint8_t value = 0;
        const auto next = [&] { return reader_.next(value, time); };
        const auto is = [&](std::uint8_t wanted)
        { return next() && value == wanted; };
        std::uint8_t before = 0;
        while (next())
        {
            if (before != 0x04 || value != 0x0E)
            {
                before = value;
                continue;
            }
            before = 0;
            if (!next())
                break;
            std::size_t size = value;
            if (is_long != (size == 0xFF))
                continue;
            if (!is(0x01) || !is(0xE0) || !is(0xFC))
                continue;
            if (is_long)
            {
                if (!is(0xF4) || !next())
                    continue;
                size = value;
                if (!next())
                    break;
                size |= std::size_t{value} << 8;
            }
            else
                size = size < 3 ? 0 : size - 3;
            if (size == 0 || size > 8192 || !is(code))
                continue;
            bytes data;
            data.reserve(size - 1);
            while (data.size() < size - 1)
            {
                if (!next())
                    return std::nullopt;
                data.push_back(value);
            }
            return data;
        }
        return std::nullopt;
    }

    /// The answer to a long command starts with a status, zero for done.
    bytes ask(std::uint8_t code, const bytes& data, std::uint8_t answer_code,
              bool is_long)
    {
        // An erase of 64 KB is the slowest.
        constexpr milliseconds longest{3000};
        send(code, data, is_long);
        auto answer = receive(answer_code, is_long, longest);
        if (!answer)
            throw flash_error(problem::no_answer, "The chip did not respond.");
        if (is_long && (answer->empty() || answer->front() != 0))
            throw flash_error(problem::refused,
                              "The chip did not accept a command.");
        return std::move(*answer);
    }

    port& port_;
    reader reader_;
    /// The ROM of the BK7231N answers, not a start-up program in the flash.
    bool rom_ = false;
    bool unprotected_ = false;
    std::uint32_t flash_id_ = 0;
};

} // namespace

std::unique_ptr<board> connect_beken(port& through,
                                     const connect_options& options)
{
    auto made = std::make_unique<beken_board>(through);
    made->connect(options);
    return made;
}

} // namespace board_flasher
