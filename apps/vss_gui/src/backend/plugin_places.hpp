//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// The places a plugin may record, as the setup on the screen has them: a port
// by its name, a link by the names of its ends ("COM3 - COM4"). Built on the
// GUI thread from the backend's own lists and handed to the plugin service as
// an immutable table, so the service never reads a GUI object.
//

#pragma once

#include "backend/service_plugin_backend.hpp"
#include "backend/studio_backend.hpp"

#include <vss/core/hub.hpp>

#include <map>
#include <memory>
#include <string>

namespace vss::gui
{

std::shared_ptr<const plugin_place_table>
make_plugin_place_table(const StudioBackend& backend);

/// The ports of the setup, as the endpoints of `source`, by name: what a
/// plugin that replays data writes to.
std::shared_ptr<const plugin_endpoint_table>
make_plugin_endpoint_table(const StudioBackend& backend,
                           const vss::hub& source);

/// The ports and links that have another name in `after` than in `before`, old
/// name to new name. A name that is still in use, or that was in use before,
/// is not in it: it is another port's.
std::map<std::string, std::string>
renamed_places(const plugin_place_table& before,
               const plugin_place_table& after);

/// Publishes the places to `plugins` now and whenever the ports, the links or
/// the control lines of `backend` change. A burst of changes becomes one table,
/// at most 100 ms after the first of them, however long the burst lasts.
/// `source` is the hub of the backend's studio. All three outlive `plugins`.
void publish_plugin_places(const StudioBackend& backend,
                           ServicePluginBackend& plugins,
                           const vss::hub& source);

} // namespace vss::gui
