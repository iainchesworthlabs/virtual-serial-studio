//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/locations.hpp>

#include "platform/locations_platform.hpp"

#include <vss/plugin/access.hpp>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace vss::plugin
{

namespace
{

namespace fs = std::filesystem;

/// Studio's own plugin folder: `studio-plugins` next to the folder that
/// holds the programs.  The text is cut and joined and nothing is looked
/// up, so a link in the path is neither followed nor checked here.
fs::path studio_folder(const fs::path& program_directory)
{
    fs::path programs = program_directory;
    // "a/b/" has an empty last name; its parent is "a/b", the folder itself.
    if (!programs.has_filename())
        programs = programs.parent_path();
    return programs.parent_path() / "studio-plugins";
}

void add_root(std::vector<plugin_root>& roots, fs::path directory,
              plugin_scope scope)
{
    if (directory.empty())
        return;
    plugin_root root;
    root.directory = std::move(directory);
    root.scope = scope;
    roots.push_back(std::move(root));
}

/// The folder itself when it is there, else the nearest folder above it that
/// is: the one whose owner decides who can create the folder.
fs::path nearest_existing(fs::path folder)
{
    std::error_code ignored;
    while (!folder.empty() && !fs::exists(folder, ignored))
    {
        const fs::path parent = folder.parent_path();
        if (parent == folder)
            break;
        folder = parent;
    }
    return folder;
}

} // namespace

void apply_policy_folder(plugin_locations& found, const policy& rules,
                         const write_access_probe& probe)
{
    if (rules.machine_plugin_folder.empty())
        return;
    const auto machine = std::ranges::find_if(
        found.roots, [](const plugin_root& root)
        { return root.scope == plugin_scope::for_everyone; });

    const std::u8string text(rules.machine_plugin_folder.begin(),
                             rules.machine_plugin_folder.end());
    const fs::path folder(text);
    const fs::path checked = nearest_existing(folder);
    std::string explain;
    const result<write_access> who = probe ? probe(checked, &explain)
                                           : who_can_write(checked, &explain);
    if (who.has_value() && *who == write_access::administrators_only)
    {
        if (machine != found.roots.end())
        {
            machine->directory = folder;
        }
        else
        {
            plugin_root root;
            root.directory = folder;
            root.scope = plugin_scope::for_everyone;
            found.roots.push_back(std::move(root));
        }
        return;
    }

    if (machine != found.roots.end())
        found.roots.erase(machine);
    found.notice = "The policy file names " + rules.machine_plugin_folder +
                   " as the machine plugin folder, which is not used: ";
    found.notice += who.has_value()
                        ? "it can be changed by someone who is not an "
                          "administrator"
                        : "it cannot be examined";
    if (!explain.empty())
        found.notice += " (" + explain + ")";
    found.notice += '.';
}

plugin_locations plugin_locations_for(const fs::path& program_directory)
{
    try
    {
        plugin_locations found;
        if (!program_directory.empty())
        {
            add_root(found.roots, studio_folder(program_directory),
                     plugin_scope::with_studio);
        }
        add_root(found.roots, platform::machine_plugin_folder(),
                 plugin_scope::for_everyone);
        add_root(found.roots, platform::user_plugin_folder(),
                 plugin_scope::for_user);
        found.policy_file = platform::policy_file_path();
        if (!found.policy_file.empty())
        {
            // A policy that is not there, or cannot be trusted, moves
            // nothing.
            const loaded_policy loaded = load_policy(found.policy_file);
            if (loaded.rules.has_value() && !loaded.problem.failed())
                apply_policy_folder(found, *loaded.rules);
        }
        return found;
    }
    catch (...)
    {
        // Out of memory, or a path that cannot be built: nothing is found.
        return {};
    }
}

} // namespace vss::plugin
