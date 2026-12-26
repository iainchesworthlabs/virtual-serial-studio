//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "local_error.hpp"

#include <boost/virtual_serial/error.hpp>

namespace vss::agent
{

error_code local_error(const wire_error& error)
{
    const auto& serial = boost::virtual_serial::error_category();
    if (error.category == serial.name())
        return {error.value, serial};
    return from_wire(error);
}

} // namespace vss::agent
