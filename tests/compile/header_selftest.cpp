//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Includes every public header on its own to prove each one is
// self-contained.

#include <vss/agent/client.hpp>
#include <vss/agent/local_stream.hpp>
#include <vss/agent/proto/error.hpp>
#include <vss/agent/proto/frame.hpp>
#include <vss/agent/proto/message.hpp>
#include <vss/agent/server.hpp>

#include <vss/core/bus_line.hpp>
#include <vss/core/bytes.hpp>
#include <vss/core/control_lines.hpp>
#include <vss/core/endpoint.hpp>
#include <vss/core/error.hpp>
#include <vss/core/event.hpp>
#include <vss/core/hub.hpp>
#include <vss/core/line_break.hpp>
#include <vss/core/link.hpp>
#include <vss/core/serial_settings.hpp>
#include <vss/core/stats.hpp>
#include <vss/core/traffic_log.hpp>
#include <vss/core/transport.hpp>
#include <vss/core/types.hpp>

#include <vss/license/error.hpp>
#include <vss/license/license.hpp>
#include <vss/license/sign.hpp>
#include <vss/license/signed_file.hpp>
#include <vss/license/test_keys.hpp>

#include <vss/update/error.hpp>
#include <vss/update/feed.hpp>
#include <vss/update/select.hpp>
#include <vss/update/version.hpp>

#include <vss/ports/com0com.hpp>
#include <vss/ports/loopback_transport.hpp>
#include <vss/ports/native_lines.hpp>
#include <vss/ports/serial_enumeration.hpp>
#include <vss/ports/serial_transport.hpp>
#include <vss/ports/virtual_port.hpp>

#include <vss/config/document.hpp>

#include <vss/plugin/access.hpp>
#include <vss/plugin/api_adapter.hpp>
#include <vss/plugin/api_capture.hpp>
#include <vss/plugin/api_decoder.hpp>
#include <vss/plugin/api_engine.hpp>
#include <vss/plugin/api_fixture.hpp>
#include <vss/plugin/api_generator.hpp>
#include <vss/plugin/api_instance.hpp>
#include <vss/plugin/api_licence.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/api_modifier.hpp>
#include <vss/plugin/api_panel.hpp>
#include <vss/plugin/discover.hpp>
#include <vss/plugin/error.hpp>
#include <vss/plugin/hash.hpp>
#include <vss/plugin/host/bundle_point.hpp>
#include <vss/plugin/host/bundle_sections.hpp>
#include <vss/plugin/host/capture_point.hpp>
#include <vss/plugin/host/control_point.hpp>
#include <vss/plugin/host/control_relay.hpp>
#include <vss/plugin/host/decode_store.hpp>
#include <vss/plugin/host/decoder_point.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/host/generator_feed.hpp>
#include <vss/plugin/host/generator_point.hpp>
#include <vss/plugin/host/instances.hpp>
#include <vss/plugin/host/licence_point.hpp>
#include <vss/plugin/host/panel_point.hpp>
#include <vss/plugin/host/process.hpp>
#include <vss/plugin/host/recording.hpp>
#include <vss/plugin/host/runner.hpp>
#include <vss/plugin/host/secret_point.hpp>
#include <vss/plugin/host/service.hpp>
#include <vss/plugin/host/start_plan.hpp>
#include <vss/plugin/host/traffic_tap.hpp>
#include <vss/plugin/install.hpp>
#include <vss/plugin/licence.hpp>
#include <vss/plugin/lifecycle.hpp>
#include <vss/plugin/locations.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/measure.hpp>
#include <vss/plugin/panel_view.hpp>
#include <vss/plugin/parameters.hpp>
#include <vss/plugin/policy.hpp>
#include <vss/plugin/protocol.hpp>
#include <vss/plugin/revocations.hpp>
#include <vss/plugin/session.hpp>
#include <vss/plugin/signature.hpp>
#include <vss/plugin/trust_store.hpp>
#include <vss/plugin/verify.hpp>
#include <vss/rules/compile.hpp>
#include <vss/rules/machine.hpp>
#include <vss/rules/model.hpp>
#include <vss/rules/parse.hpp>
#include <vss/rules/random.hpp>
#include <vss/rules/scheduler.hpp>

#include <vss/studio/studio.hpp>

#include <vss/testkit/harness.hpp>

#include <cstdio>
#include <exception>

int main()
try
{
    // Touch a few symbols so the translation unit is not optimised away.
    const auto size = vss::parse_byte_size("64KB");
    const auto label = vss::to_label(vss::serial_settings{});
    std::printf("headers ok: %s %s\n", size ? "size" : "no-size",
                label.c_str());
    return size && *size == std::uint64_t{64} * 1024 ? 0 : 1;
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "error: %s\n", error.what());
    return 2;
}
catch (...)
{
    std::fputs("error: unknown exception\n", stderr);
    return 2;
}
