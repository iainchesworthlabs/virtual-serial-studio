//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "device_port.hpp"

#include <algorithm>
#include <utility>

namespace boards
{

using namespace std::chrono_literals;
using namespace vss::plugin;
using std::chrono::milliseconds;

namespace
{

/// Studio stops reading the device at `device_window`, so this has to be well
/// below it.
constexpr std::size_t acknowledge_at = device_window / 4;

} // namespace

device_port::~device_port()
{
    close();
}

waiting device_port::patience(milliseconds time) const
{
    waiting out;
    out.patience = time;
    out.meanwhile = meanwhile_;
    return out;
}

void device_port::opened(const api_message& message)
{
    const auto body = decode_as<device_opened_message>(message);
    if (!body)
        return;
    const std::scoped_lock lock(mutex_);
    session_ = body->session;
    path_ = body->path;
    if (!body->took_over.empty())
        took_over_ = body->took_over;
}

void device_port::open(const device_open_message& how)
{
    auto wait = patience(20s);
    // A session that nobody waits for would hold the device, so this wait is
    // not cut short.
    wait.meanwhile = {};
    wait.on_answer = [this](const api_message& message) { opened(message); };
    link_.ask(how, std::move(wait));
    static_cast<void>(session());
}

void device_port::close() noexcept
{
    device_close_message body;
    {
        const std::scoped_lock lock(mutex_);
        body.session = std::exchange(session_, 0);
    }
    if (body.session == 0)
        return;
    try
    {
        link_.ask(body);
    }
    catch (const std::exception&)
    {
        // Studio ends the session itself when the plugin or the device is
        // gone, and there is nobody to tell.
        return;
    }
}

std::string device_port::path() const
{
    const std::scoped_lock lock(mutex_);
    return path_;
}

std::string device_port::took_over() const
{
    const std::scoped_lock lock(mutex_);
    return took_over_;
}

std::uint64_t device_port::session() const
{
    const std::scoped_lock lock(mutex_);
    if (session_ == 0)
        throw device_lost(lost_.empty()
                              ? "The connection to the device is not open."
                              : lost_);
    return session_;
}

std::size_t device_port::read(std::uint8_t* into, std::size_t size,
                              milliseconds timeout)
{
    const auto until = std::chrono::steady_clock::now() + timeout;
    std::size_t got = 0;
    for (;;)
    {
        meanwhile_();
        std::unique_lock lock(mutex_);
        const auto left = std::chrono::duration_cast<milliseconds>(
            until - std::chrono::steady_clock::now());
        changed_.wait_for(lock, std::clamp(left, 0ms, 100ms),
                          [&] { return !waiting_.empty() || session_ == 0; });
        if (!waiting_.empty())
        {
            got = std::min(size, waiting_.size());
            const auto end =
                waiting_.begin() + static_cast<std::ptrdiff_t>(got);
            std::copy(waiting_.begin(), end, into);
            waiting_.erase(waiting_.begin(), end);
            break;
        }
        if (session_ == 0)
            throw device_lost(lost_.empty()
                                  ? "The connection to the device is not open."
                                  : lost_);
        if (left <= 0ms)
            return 0;
    }
    acknowledge(got);
    return got;
}

void device_port::acknowledge(std::size_t bytes)
{
    device_ack_message body;
    {
        const std::scoped_lock lock(mutex_);
        unacknowledged_ += bytes;
        if (unacknowledged_ < acknowledge_at || session_ == 0)
            return;
        body.session = session_;
        body.bytes =
            static_cast<std::uint32_t>(std::exchange(unacknowledged_, 0));
    }
    link_.tell(body);
}

void device_port::write(const std::uint8_t* data, std::size_t size)
{
    for (std::size_t done = 0; done < size;)
    {
        const std::size_t part = std::min(size - done, max_device_write);
        device_write_message body;
        body.session = session();
        body.data.assign(data + done, data + done + part);
        // Slow enough for 9600 baud, which takes a millisecond for a byte.
        link_.ask(body, patience(10s + milliseconds(2 * part)));
        done += part;
    }
}

void device_port::discard_input()
{
    device_set_message body;
    body.session = session();
    body.discard = true;
    std::size_t dropped = 0;
    auto wait = patience(10s);
    // On the reading thread: what comes after the answer is new, and stays.
    wait.on_answer = [&](const api_message&)
    {
        const std::scoped_lock lock(mutex_);
        dropped = waiting_.size();
        waiting_.clear();
    };
    link_.ask(body, std::move(wait));
    acknowledge(dropped);
}

void device_port::set_speed(std::uint32_t baud)
{
    device_set_message body;
    body.session = session();
    body.baud = baud;
    link_.ask(body, patience(10s));
}

void device_port::set_lines(const std::vector<board_flasher::line_step>& steps)
{
    device_steps_message body;
    body.session = session();
    milliseconds total{0};
    for (const auto& each : steps)
    {
        device_step step;
        step.dtr = each.dtr;
        step.rts = each.rts;
        step.wait_ms = static_cast<std::uint32_t>(each.wait.count());
        body.steps.push_back(step);
        total += each.wait;
    }
    if (body.steps.empty())
        return;
    try
    {
        link_.ask(body, patience(10s + total));
    }
    catch (const host_error&)
    {
        if (!may_vanish_)
            throw;
    }
}

void device_port::reopen(milliseconds timeout)
{
    device_reopen_message body;
    body.session = session();
    body.timeout_ms = static_cast<std::uint32_t>(
        std::clamp<std::int64_t>(timeout.count(), 1, max_device_reopen_ms));
    auto wait = patience(timeout + 10s);
    wait.on_answer = [this](const api_message& message)
    {
        opened(message);
        // What came before the restart is of no use now.
        const std::scoped_lock lock(mutex_);
        unacknowledged_ += waiting_.size();
        waiting_.clear();
    };
    link_.ask(body, std::move(wait));
}

void device_port::take(const device_data_message& data)
{
    const std::scoped_lock lock(mutex_);
    if (data.session != session_)
        return;
    for (const auto each : data.data)
        waiting_.push_back(static_cast<std::uint8_t>(each));
    received_ += data.data.size();
    changed_.notify_all();
}

std::uint64_t device_port::received() const
{
    const std::scoped_lock lock(mutex_);
    return received_;
}

void device_port::closed(const device_closed_message& body)
{
    const std::scoped_lock lock(mutex_);
    if (body.session != session_)
        return;
    session_ = 0;
    switch (body.code)
    {
    case device_closed_code::unplugged:
        lost_ = "The board was disconnected from the computer.";
        break;
    case device_closed_code::taken_back:
        lost_ = "Studio stopped the connection on your instruction.";
        break;
    case device_closed_code::failed:
    case device_closed_code::host_stopped:
        lost_ = body.reason.empty() ? "Studio stopped the connection."
                                    : body.reason;
        break;
    }
    changed_.notify_all();
}

} // namespace boards
