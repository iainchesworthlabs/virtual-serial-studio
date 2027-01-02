// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// Talks to the start-up program of a microcontroller over a serial port:
// tells which chip it is, reads its flash memory, writes it and starts the
// program in it.  Supported: the ESP32 family and the ESP8266 (through
// Espressif's esp-serial-flasher, Apache-2.0), and the Beken BK7231N and
// BK7231T.  README.md has an example.
//
// The library opens no port and starts no thread.  The caller implements
// `port`, and every function runs on the caller's thread until it is done.
//
// Stopping.  A function of the caller's `port`, or a `progress`, may throw
// whatever it likes, at any time: the exception comes out of the function of
// this library that was running.  `read` is called at least every 200
// milliseconds while the library waits, so that is the place to look for a
// stop.  The flash memory is then left as it is at that moment, and the
// `board` can only be destroyed.

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace board_flasher
{

using milliseconds = std::chrono::milliseconds;

/// One step for the lines: what to set, then how long to wait.  True is
/// asserted, which is a low voltage on the pin of the adapter.
struct line_step
{
    std::optional<bool> dtr;
    std::optional<bool> rts;
    milliseconds wait{0};
};

/// An open serial port, 8 data bits, no parity, one stop bit.  The caller
/// implements it.  Every function may throw.
class port
{
public:
    virtual ~port() = default;

    /// Waits for at most `timeout` for the first byte, then returns what is
    /// there, at most `size` bytes.  Zero: nothing came.
    virtual std::size_t read(std::uint8_t* into, std::size_t size,
                             milliseconds timeout) = 0;
    /// Sends everything.
    virtual void write(const std::uint8_t* data, std::size_t size) = 0;
    /// Forgets what was received and not read yet.
    virtual void discard_input() = 0;
    /// Changes the speed, once everything that was written has been sent.
    virtual void set_speed(std::uint32_t baud) = 0;
    /// Carries the steps out in order.  Their times matter, so a port that is
    /// reached through another program must send them as one request.  Steps
    /// without a line are only a wait.  It is no error when the device goes
    /// away during the steps and `reset_kind::usb_inside` is in use: `reopen`
    /// is called next.
    virtual void set_lines(const std::vector<line_step>& steps) = 0;
    /// Waits for at most `timeout` until the device is there, and opens it
    /// again at the speed it had.  A chip with a USB port of its own goes
    /// away for a moment when it restarts.  Throws when it did not come back.
    virtual void reopen(milliseconds timeout) = 0;
};

enum class problem
{
    /// The chip did not answer.
    no_answer,
    /// What answered is not a chip that this library knows.
    unknown_chip,
    /// The chip answered with something that can't be right.
    bad_answer,
    /// The chip said no.
    refused,
    /// Flash encryption, secure boot or secure download mode is on, so the
    /// chip is not written.
    secured,
    /// The range is not in the flash memory, is not on a sector, or holds
    /// what can't be replaced (`board_info::write_from`).
    bad_range,
    /// The flash memory does not hold what was written.
    verify_failed,
    /// The chip can't do this.
    unsupported
};

class flash_error : public std::runtime_error
{
public:
    flash_error(problem what, const std::string& text)
        : std::runtime_error(text), what_(what)
    {
    }
    problem code() const noexcept { return what_; }

private:
    problem what_;
};

enum class family
{
    /// The ESP32 family and the ESP8266.
    esp,
    /// BK7231N and BK7231T.
    beken
};

/// How the chip gets into its start-up program, and out of it.
enum class reset_kind
{
    /// For `esp`: the usual two transistors, DTR on the boot pin and RTS on
    /// the reset pin.  For `beken`: RTS on the reset pin (CEN).
    lines,
    /// For `esp`: the USB port inside the chip (303A:1001).
    usb_inside,
    /// A person does it.  For `esp` they hold the boot button while they
    /// press reset, for `beken` they take the power away and give it back.
    by_hand
};

struct connect_options
{
    family kind = family::esp;
    reset_kind reset = reset_kind::lines;
    /// How long to try.  Zero: until it works or the port throws.
    milliseconds timeout{10000};
};

/// What `find_chip` looks for, and how.
struct find_options
{
    bool esp = true;
    bool beken = true;
    /// Restart the chip through DTR and RTS first, wired as `reset_kind::lines`
    /// says for each family.
    bool lines = true;
    /// Then, or only, wait for a person to restart it (`reset_kind::by_hand`).
    bool person = true;
    /// Called when the wait for the person starts.
    std::function<void()> ask_person;
    /// How long to try.  Zero: until it works or the port throws, if a person
    /// is there to do something, and otherwise once.
    milliseconds timeout{0};
};

struct finding
{
    family kind = family::esp;
    /// A person restarted the chip, or it was in its start-up program before.
    /// `board::connect` then has to use `reset_kind::by_hand`.
    bool by_person = false;
};

struct board_info
{
    family kind = family::esp;
    /// "ESP32-S3", "BK7231N".
    std::string chip;
    /// Empty for a chip that does not tell one (Beken).
    std::optional<std::array<std::uint8_t, 6>> mac;
    std::uint32_t flash_size = 0;
    /// The smallest part that can be erased, and what a write must start on.
    std::uint32_t sector_size = 4096;
    /// Nothing below this address is ever written.  Zero but for the BK7231T,
    /// whose start-up program is at the start of the flash memory: without it
    /// the chip can't be reached over its serial port again.
    std::uint32_t write_from = 0;
    /// Flash encryption, secure boot or secure download mode is on.  Such a
    /// chip is identified and not written.
    bool secured = false;
    /// Beken: false when this library has not seen the version of the chip's
    /// start-up program before.  `chip` is then what is most likely.
    bool boot_known = true;
};

/// The bytes done and the bytes to do.
using progress = std::function<void(std::uint32_t done, std::uint32_t total)>;

/// "aa:bb:cc:dd:ee:ff"
std::string mac_text(const std::array<std::uint8_t, 6>& mac);

/// Tells which family of chip is there, without writing anything to its flash
/// memory.  The port must be open at 115200 baud.  The chip is then in its
/// start-up program: use `board::connect` next.  None: nothing answered.
/// For a chip with its own USB port, use `board::connect` alone.
std::optional<finding> find_chip(port& through, const find_options& options);

/// A chip that runs its start-up program.
class board
{
public:
    /// Starts the chip's start-up program, connects to it and asks which chip
    /// it is.  The port must be open at 115200 baud, and must outlive the
    /// board.  Nothing is written to the flash memory.
    static std::unique_ptr<board> connect(port& through,
                                          const connect_options& options);

    virtual ~board() = default;
    board(const board&) = delete;
    board& operator=(const board&) = delete;

    const board_info& info() const noexcept { return info_; }

    /// Changes the speed of the chip and of the port.
    virtual void set_speed(std::uint32_t baud) = 0;

    /// Reads any range.  Each part is checked with a sum from the chip and
    /// read again when it does not agree.
    std::vector<std::uint8_t> read(std::uint32_t at, std::uint32_t size,
                                   const progress& tell = {});

    /// Erases whole sectors.  After it they read as 0xFF.
    void erase(std::uint32_t at, std::uint32_t size, const progress& tell = {});
    /// Erases everything from `board_info::write_from`.
    void erase_all(const progress& tell = {});

    /// Erases the sectors of the range, writes it, and compares it with a sum
    /// that the chip makes of its flash memory.  `at` must be the start of a
    /// sector.  The rest of the last sector reads as 0xFF afterwards.
    void write(std::uint32_t at, const std::vector<std::uint8_t>& data,
               const progress& tell = {});

    /// Starts the program in the flash memory.  The port has the speed
    /// `program_baud` before the chip starts, so the first line it prints is
    /// not lost.  False: the chip has to be restarted by a person.  Only
    /// destroy the board after this.
    virtual bool restart(std::uint32_t program_baud) = 0;

protected:
    board() = default;
    virtual void do_read(std::uint32_t at, std::uint8_t* into,
                         std::uint32_t size, const progress& tell) = 0;
    virtual void do_erase(std::uint32_t at, std::uint32_t size,
                          const progress& tell) = 0;
    virtual void do_write(std::uint32_t at,
                          const std::vector<std::uint8_t>& data,
                          const progress& tell) = 0;

    board_info info_;

private:
    void may_write(std::uint32_t at, std::uint64_t size) const;
};

} // namespace board_flasher
