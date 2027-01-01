// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// Inside the library: what each family of chips provides.

#pragma once

#include "board_flasher.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace board_flasher
{

std::unique_ptr<board> connect_esp(port& through,
                                   const connect_options& options);
std::unique_ptr<board> connect_beken(port& through,
                                     const connect_options& options);

/// Only waits.
inline void pause(port& on, milliseconds time)
{
    line_step step;
    step.wait = time;
    on.set_lines({step});
}

/// How long is left.  It counts what the port was asked to wait for as well as
/// the clock, so that a simulated port does not have to take the time.
class patience
{
public:
    /// The longest that the library stays in one call of `port::read`.
    static constexpr milliseconds longest{200};

    explicit patience(milliseconds time = milliseconds{0}) { start(time); }

    void start(milliseconds time)
    {
        left_ = time;
        until_ = clock::now() + time;
    }
    milliseconds left() const
    {
        const auto by_clock =
            std::chrono::ceil<milliseconds>(until_ - clock::now());
        return std::max(milliseconds{0}, std::min(left_, by_clock));
    }
    void spend(milliseconds time) { left_ -= time; }

private:
    using clock = std::chrono::steady_clock;
    milliseconds left_{0};
    clock::time_point until_{};
};

/// Reads byte by byte from a port that gives them in parts.
class reader
{
public:
    explicit reader(port& from) : from_(from) {}

    /// False: nothing came before `time` ran out.
    bool next(std::uint8_t& out, patience& time)
    {
        while (at_ == size_)
        {
            const milliseconds left = time.left();
            if (left.count() <= 0)
                return false;
            const milliseconds slice = std::min(left, patience::longest);
            at_ = 0;
            size_ = 0;
            size_ = from_.read(bytes_.data(), bytes_.size(), slice);
            if (size_ == 0)
                time.spend(slice);
        }
        out = bytes_[at_++];
        return true;
    }
    void discard()
    {
        at_ = 0;
        size_ = 0;
        from_.discard_input();
    }

private:
    port& from_;
    std::array<std::uint8_t, 4096> bytes_{};
    std::size_t at_ = 0;
    std::size_t size_ = 0;
};

} // namespace board_flasher
