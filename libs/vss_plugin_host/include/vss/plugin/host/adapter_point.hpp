//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What an automation adapter listens on: the message `adapter.state`
// (api_adapter.hpp has its codec, and docs/plugin-api-reference.md its row).
//
//   adapter.state   plugin to host, notification
//     listening   true or false
//     address     the exact address, given only when `listening` is true
//     protocol    the name of the protocol
//
// The host keeps the last one for the plugin's page.  It acts on nothing in
// it: the address and the protocol are the plugin's own words.  A plugin that
// stops or fails has said nothing in its next run until it says so again.
// A message that is not as the codec reads it, or that asks for an answer,
// is answered `bad_request` when it has an `id`, and otherwise dropped.
//

#pragma once

#include <vss/plugin/host/extension.hpp>

#include <memory>

namespace vss::plugin::host
{

/// The extension point for one plugin.  The report goes to
/// `context.adapter_reported`.
std::unique_ptr<extension_handler>
make_adapter_point(const extension_context& context);

} // namespace vss::plugin::host
