//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sections a plugin adds to a support bundle: the messages
// `bundle.prepare` and `bundle.result`.  docs/plugins.md, section 19.5, is the
// design, and bundle_sections.hpp is the host's check of what the plugin
// lists.
//
// The host asks and the plugin answers, so the plugin sends nothing of its
// own here: `take` takes no message.  The bundle dialog (in Studio) calls
// `prepare` for a row that the user ticked.  The handler:
//
// - refuses at once when the plugin was not granted `bundle.section`, or the
//   section's id or title are not as `check_sections` wants;
// - sends `bundle.prepare` and waits for `bundle.result` for at most 30
//   seconds from the last sign of life.  A `bundle.progress` of the plugin is
//   one, and starts the 30 seconds again, up to ten minutes in all.  A plugin
//   that goes quiet is given up on and told `bundle.cancel`;
// - tells the dialog how far the plugin is (`bundle_progress`), and cancels on
//   its asking (`cancel`): the plugin is sent `bundle.cancel`, the request
//   ends with `cancelled` set, and a late answer is dropped;
// - reads the files the plugin lists, from `bundles/<section id>/` in the
//   plugin's data directory, on the executor it was given for slow work and
//   never on the service's strand: it takes each file's size and SHA-512 from
//   one open handle (`measure_file`) and checks the whole list again with
//   `verify_sections`;
// - calls `done` once, on the service's strand, with the list as it was
//   read.  What the dialog previews and saves is read from those files and
//   checked against those hashes, which is what makes the preview and the
//   saved bytes the same.
//
// A plugin that stops before it answers makes `done` say so.  `done` is called
// when the handler goes too, so that nothing waits for it for ever.  What the
// plugin wrote stays where it is.
//

#pragma once

#include <vss/plugin/host/bundle_sections.hpp>
#include <vss/plugin/host/extension.hpp>

#include <boost/asio/any_io_executor.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vss::plugin::host
{

/// What the dialog asks for one section.
struct bundle_ask
{
    /// The section's id: the plugin's own or a reserved one.
    std::string section;
    /// The title the dialog shows, from the manifest.  Untrusted text.
    std::string title;
    bool sensitive = false;
    /// What the user chose for the section, as one JSON object.  A number may
    /// be in any form that JSON allows; the handler writes it as the codec
    /// does before it asks the plugin.
    std::string settings = "{}";
};

/// A section whose files were read.
struct bundle_prepared
{
    /// The list with the size and the hash of every file, as read.  A reader
    /// later passes it to `verify_sections` before it trusts a file.
    offered_section offered;
    verified_section verified;
};

/// How a request ended.  Either `prepared` or a reason, which is plain text
/// made here and never the plugin's own words.
struct bundle_outcome
{
    std::optional<bundle_prepared> prepared;
    std::string reason;
    /// The user cancelled it (`cancel`).  `reason` says so, as plain text.
    bool cancelled = false;
    /// The check that failed, when a check did.
    std::optional<bundle_failure> failure;
};

using bundle_done = std::function<void(bundle_outcome)>;

/// The plugin said how far it is: `done` of `total`, from 0 to `total`.
/// Called on the service's strand, for as long as the request waits.
using bundle_progress =
    std::function<void(std::uint64_t done, std::uint64_t total)>;

/// How long the host waits for a section.
struct bundle_waits
{
    /// From the request, and from each `bundle.progress`.
    std::chrono::milliseconds quiet{30'000};
    /// The most that one request may take, with all its progress.
    std::chrono::milliseconds total{600'000};
};

class bundle_point : public extension_handler
{
public:
    /// Asks the plugin for a section.  Called on the service's strand.
    /// `progress`, when it is set, is called for each `bundle.progress` of
    /// the plugin for this section.  `done` is called exactly once.
    virtual void prepare(bundle_ask ask, bundle_done done,
                         bundle_progress progress) = 0;

    /// Asks the plugin for a section, with no wish to know how far it is.
    void prepare(bundle_ask ask, bundle_done done)
    {
        prepare(std::move(ask), std::move(done), bundle_progress{});
    }

    /// Cancels the requests for `section`: the plugin is sent
    /// `bundle.cancel`, and each request is completed at once with
    /// `cancelled` set.  True when there was one.
    virtual bool cancel(std::string_view section) = 0;
};

/// The extension point for one plugin.  `slow` is where the files are read.
/// `reserved_ids` are the ids besides its own that the plugin may use.
std::unique_ptr<bundle_point> make_bundle_point(
    const extension_context& context, boost::asio::any_io_executor slow,
    std::vector<std::string> reserved_ids = {}, bundle_waits waits = {});

} // namespace vss::plugin::host
