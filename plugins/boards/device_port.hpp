//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A device session of Studio as the serial port that the flashing library
// wants.
//

#pragma once

#include "host_link.hpp"

#include <board_flasher.hpp>
#include <vss/plugin/api_device.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace boards
{

/// The session is over and the plugin did not end it.
class device_lost : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/// One thread uses it; `take` and `closed` come from the thread that reads
/// the channel.
class device_port final : public board_flasher::port
{
public:
    /// `meanwhile` is called often while the port waits, and may throw to
    /// stop.
    device_port(host_link& link, std::function<void()> meanwhile)
        : link_(link), meanwhile_(std::move(meanwhile))
    {
    }
    ~device_port() override;
    device_port(const device_port&) = delete;
    device_port& operator=(const device_port&) = delete;

    /// Throws `host_error` when Studio does not give the device.
    void open(const vss::plugin::device_open_message& how);
    /// Gives the device back.  Nothing happens when that was done before.
    void close() noexcept;

    /// The path now: it can change when the device went away and came back.
    std::string path() const;
    /// The port of Studio that was stopped for this, or empty.
    std::string took_over() const;

    /// The device can go away by itself when it restarts, which is then no
    /// error of `set_lines`.
    void may_vanish(bool value) noexcept { may_vanish_ = value; }

    /// How many bytes came in since the port was opened.
    std::uint64_t received() const;

    std::size_t read(std::uint8_t* into, std::size_t size,
                     std::chrono::milliseconds timeout) override;
    void write(const std::uint8_t* data, std::size_t size) override;
    void discard_input() override;
    void set_speed(std::uint32_t baud) override;
    void set_lines(const std::vector<board_flasher::line_step>& steps) override;
    void reopen(std::chrono::milliseconds timeout) override;

    // From the thread that reads the channel.
    void take(const vss::plugin::device_data_message& data);
    void closed(const vss::plugin::device_closed_message& body);

private:
    /// Keeps what an answer says of the session, on the reading thread, so
    /// that no byte after it is missed.
    void opened(const vss::plugin::api_message& message);
    /// The session, or throws when it is over.
    std::uint64_t session() const;
    waiting patience(std::chrono::milliseconds time) const;
    void acknowledge(std::size_t bytes);

    host_link& link_;
    const std::function<void()> meanwhile_;
    bool may_vanish_ = false;

    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::uint64_t session_ = 0;
    std::string path_;
    std::string took_over_;
    std::string lost_;
    std::deque<std::uint8_t> waiting_;
    std::uint64_t received_ = 0;
    /// Read by the plugin, and not yet told to Studio.
    std::size_t unacknowledged_ = 0;
};

} // namespace boards
