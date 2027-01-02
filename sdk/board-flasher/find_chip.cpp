// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: BSD-2-Clause
//
// Which family of chip is there: each has a greeting that only it answers.

#include "chips.hpp"

#include <vector>

namespace board_flasher
{
namespace
{

using bytes = std::vector<std::uint8_t>;

/// "Are you there?" of the Beken chips, and the answer.
constexpr std::array<std::uint8_t, 5> beken_question{0x01, 0xE0, 0xFC, 0x01,
                                                     0x00};
constexpr std::array<std::uint8_t, 8> beken_answer{0x04, 0x0E, 0x05, 0x01,
                                                   0xE0, 0xFC, 0x01, 0x00};

/// The "sync" command of the ESP chips, in its frame.
bytes esp_question()
{
    bytes out{0xC0, 0x00, 0x08, 0x24, 0x00, 0x00, 0x00,
              0x00, 0x00, 0x07, 0x07, 0x12, 0x20};
    out.insert(out.end(), 32, 0x55);
    out.push_back(0xC0);
    return out;
}

line_step lines(bool dtr, bool rts, int wait_ms)
{
    line_step out;
    out.dtr = dtr;
    out.rts = rts;
    out.wait = milliseconds{wait_ms};
    return out;
}

class finder
{
public:
    finder(port& through, const find_options& options)
        : port_(through), options_(options)
    {
    }

    std::optional<finding> run()
    {
        port_.discard_input();
        // A Beken chip stays in its start-up program once it has answered.
        if (options_.beken && ask(milliseconds{60}, false))
            return finding{*found_, true};
        patience time(options_.timeout);
        do
        {
            if (options_.lines && with_lines(time))
                return finding{*found_, false};
            if (options_.person)
            {
                if (options_.ask_person)
                    options_.ask_person();
                if (ask(options_.timeout, options_.esp))
                    return finding{*found_, true};
                return std::nullopt;
            }
        } while (options_.lines && time.left().count() > 0);
        return std::nullopt;
    }

private:
    static constexpr milliseconds answer_time{5};

    bool with_lines(patience& time)
    {
        if (options_.esp)
            for (int attempt = 0; attempt < 2; ++attempt)
            {
                // DTR on is boot pin low, RTS on is reset.
                port_.set_lines(
                    {lines(false, false, 0), lines(false, true, 100),
                     lines(true, false, 50), lines(false, false, 0)});
                seen_.clear();
                port_.discard_input();
                time.spend(milliseconds{600});
                if (ask(milliseconds{400}, true, false))
                    return true;
            }
        if (options_.beken)
        {
            // Together they do nothing on an ESP board; RTS resets a Beken
            // chip that has it on CEN.
            port_.set_lines({lines(true, true, 0)});
            const bool early = ask(milliseconds{200}, false);
            port_.set_lines({lines(false, false, 0)});
            time.spend(milliseconds{1000});
            return early || ask(milliseconds{800}, false);
        }
        return false;
    }

    /// Asks again and again.  A Beken chip listens for a moment only, so its
    /// question is the one that never waits.  Without `longest` it goes on
    /// until the port throws.
    bool ask(milliseconds longest, bool esp, bool beken = true)
    {
        constexpr int esp_every = 8;
        static const bytes sync = esp_question();
        bytes thrice;
        for (int i = 0; i < 3; ++i)
            thrice.insert(thrice.end(), beken_question.begin(),
                          beken_question.end());
        beken = beken && options_.beken;

        patience time(longest);
        for (int turn = 0; longest.count() <= 0 || time.left().count() > 0;
             turn = (turn + 1) % esp_every)
        {
            if (esp && turn == 0)
                port_.write(sync.data(), sync.size());
            if (beken)
                port_.write(thrice.data(), thrice.size());
            if (listen())
                return true;
            time.spend(answer_time);
        }
        return false;
    }

    bool listen()
    {
        std::array<std::uint8_t, 512> part{};
        const std::size_t size =
            port_.read(part.data(), part.size(), answer_time);
        seen_.insert(seen_.end(), part.begin(),
                     part.begin() + static_cast<std::ptrdiff_t>(size));
        for (std::size_t at = 0; at < seen_.size(); ++at)
        {
            if (options_.beken && at + beken_answer.size() <= seen_.size() &&
                std::equal(beken_answer.begin(), beken_answer.end(),
                           seen_.begin() + static_cast<std::ptrdiff_t>(at)))
                found_ = family::beken;
            // A frame with the answer to "sync", which is short.
            else if (options_.esp && at + 5 <= seen_.size() &&
                     seen_[at] == 0xC0 && seen_[at + 1] == 0x01 &&
                     seen_[at + 2] == 0x08 && seen_[at + 3] <= 4 &&
                     seen_[at + 4] == 0)
                found_ = family::esp;
            if (found_)
                return true;
        }
        // What can still be the start of an answer.
        constexpr std::size_t keep = beken_answer.size() - 1;
        if (seen_.size() > keep)
            seen_.erase(seen_.begin(),
                        seen_.end() - static_cast<std::ptrdiff_t>(keep));
        return false;
    }

    port& port_;
    const find_options& options_;
    bytes seen_;
    std::optional<family> found_;
};

} // namespace

std::optional<finding> find_chip(port& through, const find_options& options)
{
    return finder(through, options).run();
}

} // namespace board_flasher
