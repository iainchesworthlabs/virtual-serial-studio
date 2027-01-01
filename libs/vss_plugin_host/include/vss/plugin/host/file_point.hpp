//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files that the user picked: the messages `file.*`
// (vss/plugin/api_file.hpp).  docs/plugins.md, section 7.12, is the design.
//
// The handler opens a path only when `chosen_paths` has it, and that holds
// what the user gave in a path control or question of a panel, as Studio's own
// window sent it.  A path that the plugin made up, or only showed, is refused.
//
// The list belongs to one start of one plugin.  Make one for each call of the
// extension factory and give it to `panel_hub::make_point` and here.  It is
// used on the service's strand only.
//

#pragma once

#include <vss/plugin/api_file.hpp>
#include <vss/plugin/host/extension.hpp>

#include <boost/asio/any_io_executor.hpp>

#include <memory>
#include <string>
#include <vector>

namespace vss::plugin::host
{

class chosen_paths
{
public:
    void add(std::string path, file_access access, bool folder);
    /// Whether the user picked this path for this, as a file or as a folder.
    bool has(const std::string& path, file_access access,
             bool folder) const noexcept;
    void clear() noexcept { paths_.clear(); }

private:
    struct chosen
    {
        std::string path;
        file_access access = file_access::read;
        bool folder = false;
        friend bool operator==(const chosen&, const chosen&) = default;
    };
    std::vector<chosen> paths_;
};

/// `slow` runs the reading and the writing, which can block.
std::unique_ptr<extension_handler>
make_file_point(const extension_context& context,
                std::shared_ptr<chosen_paths> chosen,
                const boost::asio::any_io_executor& slow);

} // namespace vss::plugin::host
