//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "token_file_argument.hpp"

#include <vss/control/proto/token.hpp>

#include <cstddef>
#include <cstdio>
#include <fstream>
#include <string_view>

namespace vss_cli
{

namespace
{

using vss::control::secret_string;

/// The most bytes of a token file that are looked at.  A token is shorter.
constexpr std::size_t token_file_read_limit = 256;

/// The token on the first line of the file at `path`, without its line
/// ending.  Nothing when the file cannot be read or holds no token.  The text
/// is read into a buffer that is wiped before this returns.
std::optional<secret_string> read_token_file(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return std::nullopt;
    std::string buffer(token_file_read_limit, '\0');
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const auto count = static_cast<std::size_t>(file.gcount());

    std::optional<secret_string> token;
    if (!file.bad())
    {
        const std::string_view text(buffer.data(), count);
        std::size_t end = text.find('\n');
        // A first line that fills the buffer is too long to be a token.
        const bool complete =
            end != std::string_view::npos || count < buffer.size();
        if (end == std::string_view::npos)
            end = count;
        if (end > 0 && buffer[end - 1] == '\r')
            --end;
        if (complete && end > 0)
            token.emplace(text.substr(0, end));
    }
    vss::control::secure_wipe(buffer.data(), buffer.size());
    return token;
}

} // namespace

std::optional<secret_string> token_from_file(const std::string& path,
                                             const std::string& command)
{
    auto token = read_token_file(path);
    if (!token)
    {
        std::fprintf(stderr, "%s: cannot read a token from %s\n",
                     command.c_str(), path.c_str());
        return std::nullopt;
    }
    if (!vss::control::parse_token(*token))
    {
        std::fprintf(stderr,
                     "%s: %s does not hold a token that this version can use; "
                     "make a new one with vss_cli control token create\n",
                     command.c_str(), path.c_str());
        return std::nullopt;
    }
    return token;
}

} // namespace vss_cli
