//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <iosfwd>
#include <string>
#include <vector>

namespace vss_cli
{

class mcp_server;

/// `vss_cli mcp ...`: serves the Model Context Protocol on standard input and
/// output until the input ends.  `arguments` is everything after the program
/// name, starting with "mcp", and `version` is the version of this program.
/// Returns the process exit code: 0 when the input ended and 2 for a command
/// line it does not understand or a token file it cannot use.
int command_mcp(const std::vector<std::string>& arguments,
                const std::string& version);

/// The text of `mcp` in `--help`.
const char* mcp_usage() noexcept;

/// Answers the messages of `in`, one on each line, on `out`, in order, until
/// `in` ends.  A call that the client gives up, or that still runs when `in`
/// ends, stops waiting for bytes.
void serve_mcp(const mcp_server& server, std::istream& in, std::ostream& out);

} // namespace vss_cli
