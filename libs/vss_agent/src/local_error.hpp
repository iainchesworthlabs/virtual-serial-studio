//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#pragma once

#include <vss/agent/proto/error.hpp>
#include <vss/core/error.hpp>

namespace vss::agent
{

/// An error the agent sent, as an error of this process.  Unlike `from_wire`
/// it knows the errors of the serial library too, which the wire format does
/// not depend on.
error_code local_error(const wire_error& error);

} // namespace vss::agent
