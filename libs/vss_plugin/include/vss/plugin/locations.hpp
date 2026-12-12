//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where plugins and the administrator's policy are looked for on this
// computer.  docs/plugins.md, sections 5.2 and 8.6, are the design, with one
// change: Studio's own plugin folder is named `studio-plugins`, not
// `plugins`.  The Linux package already puts Qt's own plug-ins in
// `<install>/plugins`, and a plugin folder must not be mixed up with that
// one.
//
// The names come from the folder that holds the programs, from the
// environment and, for the machine folder, from the administrator's policy
// file.  Nothing else is read, and no plugin is looked for: the caller looks
// at what is in the folders.
//

#pragma once

#include <vss/core/error.hpp>
#include <vss/plugin/access.hpp>
#include <vss/plugin/discover.hpp>
#include <vss/plugin/policy.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace vss::plugin
{

/// Where plugins and the administrator's policy are looked for on this
/// computer, for the copy of Studio whose programs are in
/// `program_directory`.
struct plugin_locations
{
    /// The plugin folders, widest scope first: Studio's own, the machine's
    /// and the user's.  The user's is left out when it cannot be worked out.
    std::vector<plugin_root> roots;
    /// The administrator's policy file.
    std::filesystem::path policy_file;
    /// One line for a person when the policy names a machine plugin folder
    /// that is not used, and why.  Empty otherwise.  In that case the
    /// machine folder is not in `roots`.
    std::string notice;
};

/// The folders for the copy of Studio whose programs are in
/// `program_directory`, which is the folder that holds `vss_cli` and
/// `vss_gui`, such as `<install>/bin`.
///
/// - Studio's own folder (`plugin_scope::with_studio`) is
///   `<install>/studio-plugins`, next to the folder of the programs.  It is
///   made from the text of `program_directory`: a trailing separator is
///   removed and no link is resolved.  It is left out when
///   `program_directory` is empty.
/// - The machine folder (`plugin_scope::for_everyone`) and the policy file
///   are at a fixed place on each system.
/// - The user's folder (`plugin_scope::for_user`) comes from the user's
///   home or data folder, which is read from the environment where the
///   system keeps it there.  A value of the environment is used only when
///   it is an absolute path.  When no folder can be worked out for a root,
///   the root is left out, and when there is no policy file name,
///   `policy_file` is empty.
///
/// - The administrator can move the machine folder with the policy key
///   `machine_plugin_folder` (docs/plugins.md, section 8.6).  The policy is
///   read with `load_policy`, so a file that cannot be trusted moves
///   nothing.  The new folder is used only when nobody but an administrator
///   can change it (or, when it is not there yet, the nearest folder above
///   it that is); otherwise the machine folder is left out and `notice` says
///   why, because a folder that anyone can write to must not count as the
///   computer's.  The policy file does not move.
///
/// Nothing escapes as an exception.
plugin_locations
plugin_locations_for(const std::filesystem::path& program_directory);

/// How `apply_policy_folder` asks who can write to a path: the answer of
/// `who_can_write`, which a test replaces.
using write_access_probe = std::function<result<write_access>(
    const std::filesystem::path&, std::string*)>;

/// Puts the policy's `machine_plugin_folder` in place of the machine folder
/// of `found`, as `plugin_locations_for` does with the policy it reads.  It
/// changes nothing when the policy names no folder.  `probe` is
/// `who_can_write` when it is empty.
void apply_policy_folder(plugin_locations& found, const policy& rules,
                         const write_access_probe& probe = {});

} // namespace vss::plugin
