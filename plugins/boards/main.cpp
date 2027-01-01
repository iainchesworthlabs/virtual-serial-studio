//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The board plugin as a program.  Studio starts it.
//

#include "boards_plugin.hpp"
#include "platform/channel.hpp"

#include <vss/agent/proto/frame.hpp>

#include <cstdint>
#include <cstdio>
#include <exception>
#include <vector>

namespace
{

int serve(std::intptr_t channel)
{
    boards::boards_plugin plugin(
        [channel](const vss::plugin::api_message& message)
        {
            const auto frame = vss::plugin::encode_message(message);
            if (!frame)
                return false;
            const auto bytes = vss::agent::encode_frame(*frame);
            return bytes.has_value() &&
                   boards::platform::write(
                       channel,
                       reinterpret_cast<const std::uint8_t*>(bytes->data()),
                       bytes->size());
        });
    if (!plugin.start())
        return 1;

    vss::agent::frame_reader reader;
    std::vector<std::uint8_t> bytes(65536);
    for (;;)
    {
        const std::size_t size =
            boards::platform::read(channel, bytes.data(), bytes.size());
        if (size == 0)
            return 0; // Studio is gone
        reader.feed({reinterpret_cast<const vss::byte*>(bytes.data()), size});
        for (;;)
        {
            const auto frame = reader.next();
            if (!frame)
                return 1;
            if (!frame->has_value())
                break;
            // A message this version can't read is passed over.
            const auto message = vss::plugin::decode_message(**frame);
            if (message && !plugin.take(*message))
                return 0;
        }
    }
}

} // namespace

int main()
{
    try
    {
        const auto channel = boards::platform::channel();
        if (!channel)
        {
            std::fputs("This program is a plugin of Virtual Serial Studio, "
                       "which starts it.\n",
                       stderr);
            return 2;
        }
        return serve(*channel);
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
