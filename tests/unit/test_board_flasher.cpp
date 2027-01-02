//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The board flashing library (sdk/board-flasher) against its simulated chips.
//

#include <board_flasher.hpp>
#include <program_file.hpp>
#include <simulated_chip.hpp>

#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace board_flasher;

namespace
{

constexpr std::uint32_t two_megabytes = 2 * 1024 * 1024;
constexpr std::uint32_t program_start = 0x11000;

std::vector<std::uint8_t> noise(std::size_t size, unsigned seed)
{
    std::mt19937 engine(seed);
    std::vector<std::uint8_t> out(size);
    for (std::uint8_t& each : out)
        each = static_cast<std::uint8_t>(engine());
    return out;
}

struct bench
{
    explicit bench(simulated_kind kind)
        : chip(simulated_chip::make(kind, two_megabytes, {2, 0, 0, 0, 0, 7})),
          port(*chip)
    {
        chip->flash() = noise(two_megabytes, 1);
        options.kind =
            kind == simulated_kind::bk7231n || kind == simulated_kind::bk7231t
                ? family::beken
                : family::esp;
    }
    std::unique_ptr<board> connect() { return board::connect(port, options); }

    std::unique_ptr<simulated_chip> chip;
    simulated_port port;
    connect_options options;
};

/// The reason of the `flash_error` that `work` throws.
template <class Work> std::string refusal(const Work& work)
{
    try
    {
        work();
    }
    catch (const flash_error& failure)
    {
        switch (failure.code())
        {
        case problem::no_answer:
            return "no_answer";
        case problem::secured:
            return "secured";
        case problem::bad_range:
            return "bad_range";
        case problem::verify_failed:
            return "verify_failed";
        default:
            return failure.what();
        }
    }
    return "none";
}

std::string text_after_restart(bench& on)
{
    std::vector<std::uint8_t> got(256);
    const std::size_t size =
        on.port.read(got.data(), got.size(), milliseconds{10});
    return {got.begin(), got.begin() + static_cast<std::ptrdiff_t>(size)};
}

} // namespace

TEST_CASE("board flasher: every chip is identified")
{
    for (const auto& [kind, name] :
         {std::pair{simulated_kind::esp32_s3, "ESP32-S3"},
          std::pair{simulated_kind::esp32_c6, "ESP32-C6"},
          std::pair{simulated_kind::bk7231n, "BK7231N"},
          std::pair{simulated_kind::bk7231t, "BK7231T"}})
    {
        bench on(kind);
        const auto board = on.connect();
        REQUIRE_EQ(board->info().chip, std::string(name));
        REQUIRE_EQ(board->info().flash_size, two_megabytes);
        REQUIRE(!board->info().secured);
        const bool esp = on.options.kind == family::esp;
        REQUIRE_EQ(board->info().mac.has_value(), esp);
        if (esp)
            REQUIRE_EQ(mac_text(board->info().mac.value_or(
                           std::array<std::uint8_t, 6>{})),
                       std::string("02:00:00:00:00:07"));
        REQUIRE_EQ(board->info().write_from,
                   kind == simulated_kind::bk7231t ? program_start : 0u);
    }
}

TEST_CASE("board flasher: a whole flash memory is read, erased and put back")
{
    for (const auto kind : {simulated_kind::esp32_s3, simulated_kind::esp32_c6,
                            simulated_kind::bk7231n, simulated_kind::bk7231t})
    {
        bench on(kind);
        const auto before = on.chip->flash();
        const auto board = on.connect();
        board->set_speed(921600);

        on.chip->faults.damaged_reads = 2;
        std::uint32_t told = 0;
        const auto backup =
            board->read(0, two_megabytes, [&](std::uint32_t done, std::uint32_t)
                        { told = done; });
        REQUIRE(backup == before);
        REQUIRE_EQ(told, two_megabytes);
        // Not on the sectors.
        const auto some = board->read(0x12345, 77);
        REQUIRE(some ==
                std::vector<std::uint8_t>(before.begin() + 0x12345,
                                          before.begin() + 0x12345 + 77));

        const std::uint32_t from = board->info().write_from;
        board->erase_all();
        REQUIRE(on.chip->flash() != before);
        REQUIRE_EQ(int{on.chip->flash()[from]}, 0xFF);
        REQUIRE_EQ(int{on.chip->flash().back()}, 0xFF);
        // The start-up program of a BK7231T is never touched.
        REQUIRE(std::equal(before.begin(), before.begin() + from,
                           on.chip->flash().begin()));

        board->write(from, {backup.begin() + from, backup.end()});
        REQUIRE(on.chip->flash() == before);

        REQUIRE(board->restart(115200));
        REQUIRE_EQ(text_after_restart(on), std::string("program started\r\n"));
    }
}

TEST_CASE("board flasher: a write covers whole sectors and no more")
{
    for (const auto kind : {simulated_kind::esp32_s3, simulated_kind::bk7231n,
                            simulated_kind::bk7231t})
    {
        bench on(kind);
        auto wanted = on.chip->flash();
        const auto data = noise(5001, 2);
        std::fill_n(wanted.begin() + 0x20000, 8192, std::uint8_t{0xFF});
        std::copy(data.begin(), data.end(), wanted.begin() + 0x20000);
        on.connect()->write(0x20000, data);
        REQUIRE(on.chip->flash() == wanted);
    }
}

TEST_CASE("board flasher: what must not be written is refused")
{
    bench on(simulated_kind::bk7231t);
    const auto before = on.chip->flash();
    const auto board = on.connect();
    const std::vector<std::uint8_t> data(4096, 1);
    REQUIRE_EQ(refusal([&] { board->write(0, data); }),
               std::string("bad_range"));
    REQUIRE_EQ(refusal([&] { board->write(0x10000, data); }),
               std::string("bad_range"));
    REQUIRE_EQ(refusal([&] { board->erase(0, two_megabytes); }),
               std::string("bad_range"));
    REQUIRE_EQ(refusal([&] { board->write(0x11001, data); }),
               std::string("bad_range"));
    REQUIRE_EQ(refusal([&] { board->write(two_megabytes, data); }),
               std::string("bad_range"));
    REQUIRE_EQ(refusal([&] { board->write(0xFFFFF000, data); }),
               std::string("bad_range"));
    REQUIRE_EQ(refusal([&] { board->read(two_megabytes - 1, 2); }),
               std::string("bad_range"));
    REQUIRE(on.chip->flash() == before);

    bench locked(simulated_kind::esp32_s3);
    locked.chip->faults.secured = true;
    const auto secured = locked.connect();
    REQUIRE(secured->info().secured);
    REQUIRE_EQ(refusal([&] { secured->write(0, data); }),
               std::string("secured"));
    REQUIRE_EQ(refusal([&] { secured->erase_all(); }), std::string("secured"));
    REQUIRE(locked.chip->flash() == before);
}

TEST_CASE("board flasher: a flash memory that does not keep data is found out")
{
    for (const auto kind : {simulated_kind::esp32_s3, simulated_kind::bk7231n})
    {
        bench on(kind);
        on.chip->faults.bad_cell = 0x20010;
        const auto board = on.connect();
        REQUIRE_EQ(refusal([&] { board->write(0x20000, noise(4096, 3)); }),
                   std::string("verify_failed"));
    }
}

TEST_CASE("board flasher: a chip that does not answer is given up")
{
    for (const auto kind : {simulated_kind::esp32_s3, simulated_kind::bk7231n})
    {
        bench on(kind);
        on.chip->faults.silent = true;
        on.options.timeout = milliseconds{2000};
        REQUIRE_EQ(refusal([&] { on.connect(); }), std::string("no_answer"));
    }
}

namespace
{

struct stopped : std::runtime_error
{
    stopped() : std::runtime_error("stopped") {}
};

/// Throws at one of its calls, and can be a person who restarts the board.
class stubborn_port final : public simulated_port
{
public:
    stubborn_port(simulated_chip& chip, int throw_at, int restart_at = -1)
        : simulated_port(chip), chip_(chip), left_(throw_at),
          restart_(restart_at)
    {
    }
    std::size_t read(std::uint8_t* into, std::size_t size,
                     milliseconds timeout) override
    {
        count();
        return simulated_port::read(into, size, timeout);
    }
    void write(const std::uint8_t* data, std::size_t size) override
    {
        count();
        simulated_port::write(data, size);
    }

private:
    void count()
    {
        if (left_-- == 0)
            throw stopped();
        if (restart_-- == 0)
            chip_.power_cycle();
    }
    simulated_chip& chip_;
    int left_;
    int restart_;
};

} // namespace

TEST_CASE("board flasher: the port can stop the work at any call")
{
    for (const auto kind : {simulated_kind::esp32_s3, simulated_kind::bk7231n,
                            simulated_kind::bk7231t})
    {
        bench on(kind);
        bool finished = false;
        int stops = 0;
        for (int at = 0; !finished; at += 7)
        {
            stubborn_port port(*on.chip, at);
            on.chip->set_speed(115200);
            try
            {
                const auto board = board::connect(port, on.options);
                board->set_speed(460800);
                board->write(0x20000, noise(20000, 4));
                static_cast<void>(board->read(0x20000, 20000));
                finished = true;
            }
            catch (const stopped&)
            {
                ++stops;
            }
        }
        REQUIRE(stops > 5);
    }
}

TEST_CASE("board flasher: a person restarts the board")
{
    for (const auto kind : {simulated_kind::esp32_c6, simulated_kind::bk7231n,
                            simulated_kind::bk7231t})
    {
        bench on(kind);
        on.chip->hold_boot_button = true;
        on.options.reset = reset_kind::by_hand;
        on.options.timeout = milliseconds{0}; // until it works
        stubborn_port port(*on.chip, -1, 200);
        const auto board = board::connect(port, on.options);
        REQUIRE_EQ(board->info().flash_size, two_megabytes);
        // A Beken chip takes a command to restart, an ESP32 does not.
        REQUIRE_EQ(board->restart(115200), on.options.kind == family::beken);

        stubborn_port nobody(*on.chip, 200);
        on.chip->hold_boot_button = false;
        on.chip->power_cycle();
        on.chip->faults.silent = true;
        REQUIRE_THROWS_AS(board::connect(nobody, on.options), stopped);
    }
}

TEST_CASE("board flasher: the USB port inside a chip has its own reset")
{
    bench on(simulated_kind::esp32_s3);
    on.options.reset = reset_kind::usb_inside;
    on.chip->usb_inside = true;
    on.port.reopen(milliseconds{1});
    const auto board = on.connect();
    REQUIRE_EQ(board->info().chip, std::string("ESP32-S3"));
    REQUIRE(board->restart(115200));
    REQUIRE_EQ(text_after_restart(on), std::string("program started\r\n"));
}

TEST_CASE("board flasher: a blank BK7231T is not taken for a small one")
{
    // The size is found by comparing sectors, and blank ones are all equal.
    for (const std::uint32_t marked : {0x11000U, 0x15000U})
    {
        const auto chip =
            simulated_chip::make(simulated_kind::bk7231t, 4U << 20);
        simulated_port port(*chip);
        connect_options options;
        options.kind = family::beken;
        chip->flash().at(marked + 7) = 0x5A;
        REQUIRE_EQ(board::connect(port, options)->info().flash_size, 4U << 20);
    }
}

namespace
{

/// The start of an image of the ESP32 family.
std::vector<std::uint8_t> esp_image(unsigned chip, bool described,
                                    std::size_t size = 0x20000)
{
    std::vector<std::uint8_t> out(size, 0);
    out[0] = 0xE9;
    out[8] = 0xEE;
    out[12] = static_cast<std::uint8_t>(chip);
    out[23] = 1;
    const auto put = [&out](std::size_t at, const std::string& text)
    {
        std::copy(text.begin(), text.end(),
                  out.begin() + static_cast<std::ptrdiff_t>(at));
    };
    if (described)
    {
        put(32, "\x32\x54\xCD\xAB");
        put(48, "1.4");
        put(80, "weather");
    }
    return out;
}

} // namespace

TEST_CASE("board flasher: a file says what it is and where it goes")
{
    const auto look =
        [](const std::vector<std::uint8_t>& all, const std::string& name)
    {
        // No more than the caller has to read.
        const std::size_t part = std::min(all.size(), file_start_size);
        return look_at_file(
            {all.begin(), all.begin() + static_cast<std::ptrdiff_t>(part)},
            all.size(), name);
    };

    const auto program = look(esp_image(9, true), "firmware.bin");
    REQUIRE(program.kind == file_kind::program);
    REQUIRE(program.chip == "ESP32-S3");
    REQUIRE(program.address == 0x10000U);
    REQUIRE(program.text == "A program for the ESP32-S3: weather 1.4.");

    // The start-up program is at another place on some chips.
    REQUIRE(look(esp_image(0, false, 0x6000), "bootloader.bin").address ==
            0x1000U);
    REQUIRE(look(esp_image(18, false, 0x6000), "bootloader.bin").address ==
            0x2000U);
    REQUIRE(look(esp_image(13, false, 0x6000), "bootloader.bin").address == 0U);

    // A whole image: an ESP32 has nothing in its first 0x1000 bytes.
    std::vector<std::uint8_t> whole(0x1000, 0xFF);
    const auto start_up = esp_image(0, false, 0x6000);
    whole.insert(whole.end(), start_up.begin(), start_up.end());
    whole.resize(0x20000, 0xFF);
    whole[0x8000] = 0xAA;
    whole[0x8001] = 0x50;
    const auto all = look(whole, "merged.bin");
    REQUIRE(all.kind == file_kind::whole_image);
    REQUIRE(all.chip == "ESP32");
    REQUIRE(all.address == 0U);

    std::vector<std::uint8_t> old(0x100, 0);
    old[0] = 0xE9;
    old[9] = 0xF0;
    old[10] = 0x10;
    old[11] = 0x40;
    REQUIRE(look(old, "blink.bin").chip == "ESP8266");

    // Beken programs start alike; only the name tells an N from a T.
    const std::string first("\x2F\x07\xB5\x94\x35\xFF\x2A\x9B", 8);
    std::vector<std::uint8_t> app = noise(0x9000, 5);
    std::copy(first.begin(), first.end(), app.begin());
    const auto named = look(app, "OpenBK7231T_UA_1.18.0.bin");
    REQUIRE(named.kind == file_kind::program);
    REQUIRE(named.made_for == family::beken);
    REQUIRE(named.address == 0x11000U);
    REQUIRE(named.text == "A program for the BK7231T, by its name.");
    REQUIRE(look(app, "app.bin").chip.empty());
    std::vector<std::uint8_t> both = noise(0x12000, 6);
    std::copy(first.begin(), first.end(), both.begin() + 0x11000);
    REQUIRE(look(both, "app.bin").kind == file_kind::whole_image);
    REQUIRE(look(both, "app.bin").address == 0U);

    const auto beken = look(noise(0x9000, 5), "OpenBK7231N_QIO_1.18.0.bin");
    REQUIRE(beken.kind == file_kind::unknown);
    REQUIRE(beken.chip == "BK7231N");
    REQUIRE(!beken.chip_is_sure);
    REQUIRE(beken.address == 0U);
    REQUIRE(look(noise(0x9000, 5), "OpenBK7231T_UA_1.18.0.bin").address ==
            0x11000U);
    REQUIRE(look(noise(0x9000, 5), "app.0x011000.bin").address == 0x11000U);
    REQUIRE(!look(noise(0x9000, 5), "app.bin").address);
    REQUIRE(!look(noise(0x9000, 5), "0x1234567890.bin").address);
    REQUIRE(look({}, "empty.bin").kind == file_kind::unknown);
}

TEST_CASE("board flasher: a file for another chip is refused")
{
    board_info board;
    board.chip = "ESP32-C6";
    const auto start = [](const std::string& text)
    {
        std::vector<std::uint8_t> out(0x200, 0);
        std::copy(text.begin(), text.end(), out.begin());
        return out;
    };
    const auto refused = [&board](const std::vector<std::uint8_t>& file,
                                  const std::string& name = "a.bin")
    { return why_not(look_at_file(file, file.size(), name), board); };

    REQUIRE(refused(esp_image(13, true)).empty());
    REQUIRE(refused(esp_image(9, true)) ==
            "This file is for the ESP32-S3, and the board has the ESP32-C6.");
    REQUIRE(!refused(start("UF2\n")).empty());
    REQUIRE(!refused(start("\x7F"
                           "ELF"))
                 .empty());
    REQUIRE(!refused(start(std::string("RBL\0", 4))).empty());
    // A name can be wrong, so it stops nobody.
    REQUIRE(refused(noise(0x200, 1), "BK7231N.bin").empty());

    board.kind = family::beken;
    board.chip = "BK7231N";
    REQUIRE(!refused(esp_image(13, true)).empty());
    std::vector<std::uint8_t> table(0xC00, 0xFF);
    table[0] = 0xAA;
    table[1] = 0x50;
    REQUIRE(!refused(table).empty());
    REQUIRE(refused(noise(0x200, 1)).empty());
}
