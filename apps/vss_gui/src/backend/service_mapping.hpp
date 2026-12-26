//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How a snapshot of the plugin service becomes what the Plugins page shows:
// each plugin's run, its problem code, its decision and its sandbox are put
// through one function that gives it a state group, a reason and the numbers
// the sentences need. A pure function of its input, so every group can be
// made from a snapshot built by hand. It reads no file and starts nothing.
//

#pragma once

#include "backend/plugin_view.hpp"

#include <vss/license/license.hpp>
#include <vss/plugin/host/decode_store.hpp>
#include <vss/plugin/host/sandbox.hpp>
#include <vss/plugin/host/service.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/panel_view.hpp>
#include <vss/plugin/policy.hpp>
#include <vss/plugin/trust_store.hpp>
#include <vss/plugin/verify.hpp>

#include <chrono>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vss::gui
{

/// What the mapping needs besides the snapshot itself. The service does not
/// carry these; the adapter reads them off the GUI thread.
struct service_mapping_inputs
{
    /// The administrator's policy, or nothing.
    std::optional<vss::plugin::policy> rules;
    vss::plugin::install_kind install = vss::plugin::install_kind::for_one_user;
    vss::license::status licence = vss::license::no_licence();
    /// What this computer can apply to a plugin that is not running.
    vss::plugin::host::sandbox_report available;
    std::string studio_version;
    QString user_folder;
    QString machine_folder;
};

/// The page's view of the service. Plugin text is kept as it was given; the
/// page cleans it before it shows any of it.
plugin_snapshot
map_service_snapshot(const vss::plugin::host::service_snapshot& snapshot,
                     const service_mapping_inputs& inputs,
                     std::chrono::steady_clock::time_point now =
                         std::chrono::steady_clock::now());

/// Fills the identity and what a manifest says of what the plugin adds, how it
/// is timed, what it asks for and its expiry.
void fill_view_from_manifest(plugin_view& view,
                             const vss::plugin::manifest& declared);

/// A panel's view as the page draws it. The plugin's words are kept as they
/// were given; the page cleans them.
plugin_panel_view map_panel_view(const vss::plugin::panel_view& view);

/// The rows of the page's table of what a decoder found, newest first, from a
/// window of its store. The plugin's words are kept as they were given.
plugin_found_ptr
map_decode_snapshot(const vss::plugin::host::decode_snapshot& window);

/// The frames a decoder store gave for "everything after a number", as the
/// rows of the Monitor's decoded view.
plugin_frames map_decoded_frames(
    const vss::plugin::host::decode_since<vss::plugin::host::decoded_frame>&
        since);

/// The ports and links an instance's settings name (a JSON object), trimmed
/// and without repeats: the settings that `declared` has as a port, a link or
/// a place, whatever their ids, and the keys `places`, `place` and `port`. The
/// Inspector uses it to say which decoder reads a port.
std::vector<std::string>
place_names_of(const std::string& params,
               std::span<const vss::plugin::parameter> declared = {});

/// `params` with the ports and links that `renamed` lists (old name, new name)
/// under their new names, in the same settings that `place_names_of` reads.
/// The same text when none of them is named.
std::string
with_renamed_places(const std::string& params,
                    const std::map<std::string, std::string>& renamed,
                    std::span<const vss::plugin::parameter> declared = {});

/// The settings that the manifest declares for the extension point of an
/// instance, or none when it has no such point.
std::span<const vss::plugin::parameter>
declared_parameters(const std::vector<vss::plugin::extension_point>& points,
                    vss::plugin::extension_kind kind, std::string_view type);

/// The section ids of a support bundle that a plugin may use besides its own
/// (docs/plugins.md, section 19.5): `traffic` and `notes` for Diagnostics and
/// replay and `triggers` for Protocol decoding and triggers, when the plugin
/// is signed with an official key.
std::vector<std::string> reserved_bundle_sections(std::string_view plugin_id,
                                                  bool official);

/// The id a section goes by in `bundle.prepare` and as its folder in the zip.
/// A manifest declares a short id. A reserved id stands as it is; any other
/// is the plugin's id, a dot and the declared id, which is how the host tells
/// a plugin's own sections from another's.
std::string bundle_section_id(std::string_view plugin_id, bool official,
                              std::string_view declared_id);

/// "no network isolation, ..." for the parts that were not applied.
QString sandbox_missing_text(const vss::plugin::host::sandbox_report& report);

} // namespace vss::gui
