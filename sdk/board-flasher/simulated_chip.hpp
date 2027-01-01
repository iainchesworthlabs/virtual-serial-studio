// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// A microcontroller that is not there, for testing a program that uses
// board_flasher without a board: it has a flash memory, and answers as the
// start-up program of the real chip does.  It knows what this library uses
// and nothing more.  A test that passes here still has to pass on a board.

#pragma once

#include "board_flasher.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace board_flasher
{

enum class simulated_kind
{
    esp32_s3,
    esp32_c6,
    bk7231n,
    bk7231t
};

/// What can be wrong with a board, to test what a program says of it.
struct simulated_faults
{
    /// Never answers, as with a wire that is not connected.
    bool silent = false;
    /// Flash encryption is on (`esp` only).
    bool secured = false;
    /// This many of the next parts that are read arrive damaged.
    unsigned damaged_reads = 0;
    /// Writes change this address to something else, as a worn-out flash
    /// memory does.
    std::optional<std::uint32_t> bad_cell;
};

/// Used from one thread at a time.
class simulated_chip
{
public:
    static std::unique_ptr<simulated_chip>
    make(simulated_kind kind, std::uint32_t flash_size,
         const std::array<std::uint8_t, 6>& mac = {2, 0, 0, 0, 0, 1});
    virtual ~simulated_chip() = default;

    /// Bytes from the computer, sent at the speed `set_speed` set last.
    virtual void receive(const std::uint8_t* data, std::size_t size) = 0;
    /// What the chip has sent since the last call.
    virtual std::vector<std::uint8_t> take_output();
    /// The speed of the computer's side.  At another speed than the chip's,
    /// nothing that either side sends arrives in one piece.
    virtual void set_speed(std::uint32_t baud) = 0;
    /// The lines of the adapter, wired as `reset_kind::lines` says.
    virtual void set_lines(bool dtr, bool rts) = 0;
    /// The power goes off and on again.  An `esp` chip starts its program,
    /// unless `hold_boot_button` is set.
    virtual void power_cycle() = 0;

    /// What is in the flash memory now.
    std::vector<std::uint8_t>& flash() noexcept { return flash_; }
    /// The line the program prints when it starts.
    std::string program_text = "program started\r\n";
    simulated_faults faults;
    bool hold_boot_button = false;
    /// The lines are those of the USB port inside an `esp` chip.  DTR alone
    /// sets a flag, both off clear it, and RTS alone restarts the chip, into
    /// its bootloader when the flag is set.  Then the port is gone until
    /// `open_lines`.
    bool usb_inside = false;
    /// The computer opens the port: DTR goes on and RTS after it.
    void open_lines()
    {
        away_ = false;
        set_lines(true, false);
        set_lines(true, true);
    }

protected:
    std::vector<std::uint8_t> flash_;
    std::vector<std::uint8_t> output_;
    /// The USB port inside the chip went away with a restart, until the
    /// computer opens it again.
    bool away_ = false;
};

/// A `port` with a simulated chip at the other end, without real time passing.
class simulated_port : public port
{
public:
    explicit simulated_port(simulated_chip& chip) : chip_(chip) {}

    std::size_t read(std::uint8_t* into, std::size_t size,
                     milliseconds timeout) override;
    void write(const std::uint8_t* data, std::size_t size) override;
    void discard_input() override;
    void set_speed(std::uint32_t baud) override;
    void set_lines(const std::vector<line_step>& steps) override;
    void reopen(milliseconds timeout) override;

private:
    simulated_chip& chip_;
    std::vector<std::uint8_t> waiting_;
    bool dtr_ = false;
    bool rts_ = false;
};

} // namespace board_flasher
