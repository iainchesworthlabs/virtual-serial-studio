//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

// The agent's side of a `call`: which function of the studio a name means.

#pragma once

#include <vss/agent/proto/message.hpp>
#include <vss/core/error.hpp>
#include <vss/studio/studio_access.hpp>

namespace vss::agent
{

struct call_outcome
{
    result<value_reply> value;
    /// The call may have changed the ports or the links, also when it failed.
    bool changed = false;
};

/// Runs a call on `app`.  `protocol_errc::unknown_operation` for a name that
/// is not in the table and `protocol_errc::malformed_message` for arguments
/// that are not what the function takes; otherwise what the function gave.
call_outcome run_studio_call(studio_access& app, const call_request& asked);

} // namespace vss::agent
