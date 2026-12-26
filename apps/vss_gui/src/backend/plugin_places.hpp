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

#include <QStringList>

#include <map>
#include <memory>
#include <set>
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

/// The places that went with the ports in `deleted` (number to name): those
/// ports, and the links of `before` that they were on and that did not go on
/// without them. A port that was made again under its name did not go. The
/// ports that are answered for are taken out of `deleted`; one that `after`
/// still has under the same number stays in it for the next table.
std::set<std::string>
deleted_places(std::map<vss::endpoint_id, std::string>& deleted,
               const plugin_place_table& before,
               const plugin_place_table& after,
               const std::map<std::string, std::string>& renamed);

/// The names of the ports and links of the setup as it is now.
QStringList place_names_in(const StudioBackend& backend);

/// Publishes the places to `plugins` now and whenever the ports, the links or
/// the control lines of `backend` change. A burst of changes becomes one table,
/// at most 100 ms after the first of them, however long the burst lasts.
/// `source` is the hub of the backend's studio. All three outlive `plugins`.
void publish_plugin_places(const StudioBackend& backend,
                           ServicePluginBackend& plugins,
                           const vss::hub& source);

} // namespace vss::gui
