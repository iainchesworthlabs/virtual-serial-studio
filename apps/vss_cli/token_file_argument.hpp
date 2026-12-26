//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/control/proto/secret.hpp>

#include <optional>
#include <string>

namespace vss_cli
{

/// The token on the first line of the file that `--token-file` names.  When
/// the file cannot be read, or holds no token that this version can use, it
/// says so on stderr, as `command`, and gives nothing.
std::optional<vss::control::secret_string>
token_from_file(const std::string& path, const std::string& command);

} // namespace vss_cli
