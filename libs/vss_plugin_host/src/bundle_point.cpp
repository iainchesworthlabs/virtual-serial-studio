//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/bundle_point.hpp>

#include <vss/plugin/api_capture.hpp>
#include <vss/plugin/api_message.hpp>
#include <vss/plugin/host/bundle_sections.hpp>
#include <vss/plugin/host/extension.hpp>
#include <vss/plugin/manifest.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vss::plugin::host
{

namespace
{

using namespace std::chrono_literals;

/// The number a request is encoded with; the runner gives it its own.
constexpr std::uint64_t placeholder_id = 1;
/// How many sections one plugin may be asked for at the same time.
constexpr std::size_t most_pending = 8;

bundle_outcome refused(std::string reason,
                       std::optional<bundle_failure> failure = std::nullopt)
{
    bundle_outcome out;
    out.reason = std::move(reason);
    out.failure = std::move(failure);
    return out;
}

/// Reads the files of a section and checks them.  Runs on the slow
/// executor and touches nothing of the handler.
bundle_outcome read_section(const std::filesystem::path& data_directory,
                            const section_rules& rules, const bundle_ask& ask,
                            const std::vector<bundle_file>& files)
{
    offered_section offered;
    offered.id = ask.section;
    offered.title = ask.title;
    offered.sensitive = ask.sensitive;
    for (const bundle_file& file : files)
    {
        std::string path = "bundles/";
        path.append(ask.section);
        path.push_back('/');
        path.append(file.name);
        const auto measured =
            measure_file(data_directory, ask.section, path, file.size);
        if (!measured)
        {
            return refused("a file of the section could not be read as it was "
                           "listed",
                           measured.error());
        }
        offered_file listed;
        listed.path = std::move(path);
        listed.size = measured->size;
        listed.sha512 = measured->sha512;
        offered.files.push_back(std::move(listed));
    }
    const std::array<offered_section, 1> list{offered};
    auto verified = verify_sections(data_directory, list, rules);
    if (!verified)
    {
        return refused("the section's files did not pass the check",
                       verified.error());
    }
    bundle_outcome out;
    bundle_prepared prepared;
    prepared.offered = std::move(offered);
    prepared.verified = std::move(verified.value().front());
    out.prepared = std::move(prepared);
    return out;
}

class bundle_point_impl final : public bundle_point
{
public:
    bundle_point_impl(extension_context context,
                      boost::asio::any_io_executor slow,
                      std::vector<std::string> reserved_ids, bundle_waits waits)
        : context_(std::move(context)), slow_(std::move(slow)), waits_(waits),
          alive_(std::make_shared<bool>(true))
    {
        rules_.plugin_id = context_.plugin_id;
        rules_.reserved_ids = std::move(reserved_ids);
    }

    ~bundle_point_impl() override
    {
        *alive_ = false;
        try
        {
            complete_all("the plugin's host is closing");
        }
        catch (const std::exception& error)
        {
            // Nothing may leave a destructor.
            static_cast<void>(error);
        }
    }

    bool take(const api_message& message) override
    {
        if (message.op != bundle_progress_message::op())
            return false;
        progressed(message);
        return true;
    }

    void plugin_gone() override { complete_all("the plugin has stopped"); }

    bool cancel(std::string_view section) override
    {
        std::vector<std::uint64_t> found;
        for (const auto& [token, wait] : pending_)
        {
            if (wait.section == section)
                found.push_back(token);
        }
        if (found.empty())
            return false;
        tell_to_stop(section);
        for (const std::uint64_t token : found)
        {
            bundle_outcome out = refused("the section was cancelled");
            out.cancelled = true;
            complete(token, std::move(out));
        }
        return true;
    }

    void prepare(bundle_ask ask, bundle_done done,
                 bundle_progress progress) override
    {
        if (!context_.may(permission::bundle_section))
        {
            done(refused("the plugin may not add a section to a bundle"));
            return;
        }
        offered_section probe;
        probe.id = ask.section;
        probe.title = ask.title;
        probe.sensitive = ask.sensitive;
        const std::array<offered_section, 1> probes{probe};
        if (auto found = check_sections(probes, rules_))
        {
            done(refused("the section is not one the plugin may offer",
                         std::move(found)));
            return;
        }
        if (pending_.size() >= most_pending)
        {
            done(refused("the plugin is already asked for too many sections"));
            return;
        }
        bundle_prepare_message request;
        request.section = ask.section;
        // The settings come from a form, with the numbers as the form wrote
        // them; the message is written in the form it is read in.
        request.settings = json_as_written(ask.settings);
        auto encoded = encode_as(request, placeholder_id);
        if (!encoded)
        {
            done(refused("the section could not be asked for"));
            return;
        }
        const std::uint64_t token = ++tokens_;
        waiting wait;
        wait.done = std::move(done);
        wait.progress = std::move(progress);
        wait.section = ask.section;
        wait.started = clock_type::now();
        wait.timer =
            std::make_shared<boost::asio::steady_timer>(context_.executor);
        pending_.emplace(token, std::move(wait));
        arm(token);
        // The runner times the request out after the longest it may take;
        // what the host waits for is `arm`'s own.
        context_.link.request(
            std::move(*encoded),
            [alive = alive_, this, token,
             ask = std::move(ask)](error_code failure, const api_message& reply)
            {
                if (*alive)
                    answered(token, ask, failure, reply);
            },
            waits_.total + 5s);
    }

private:
    using clock_type = std::chrono::steady_clock;

    /// A request that has been sent and not completed.
    struct waiting
    {
        bundle_done done;
        bundle_progress progress;
        std::string section;
        clock_type::time_point started{};
        std::shared_ptr<boost::asio::steady_timer> timer;
    };

    /// Waits for the quiet time, or what is left of the total, whichever is
    /// less, from now.
    void arm(std::uint64_t token)
    {
        const auto found = pending_.find(token);
        if (found == pending_.end())
            return;
        const auto left = waits_.total -
                          std::chrono::duration_cast<std::chrono::milliseconds>(
                              clock_type::now() - found->second.started);
        const auto wait = std::max(std::chrono::milliseconds{0},
                                   std::min(waits_.quiet, left));
        found->second.timer->expires_after(wait);
        found->second.timer->async_wait(
            [alive = alive_, this, token](const boost::system::error_code& why)
            {
                if (why || !*alive)
                    return;
                gave_up(token);
            });
    }

    void gave_up(std::uint64_t token)
    {
        const auto found = pending_.find(token);
        if (found == pending_.end())
            return;
        tell_to_stop(found->second.section);
        complete(token, refused("the plugin did not answer in time"));
    }

    void tell_to_stop(std::string_view section)
    {
        bundle_cancel_message message;
        message.section = std::string(section);
        if (auto encoded = encode_as(message, 0);
            encoded && context_.link.notify)
            context_.link.notify(std::move(*encoded));
    }

    void progressed(const api_message& message)
    {
        const auto said = decode_as<bundle_progress_message>(message);
        if (!said)
            return;
        // One sign of life is for every request for that section.
        for (auto& [token, wait] : pending_)
        {
            if (wait.section != said->section)
                continue;
            if (wait.progress)
                wait.progress(said->done, said->total);
            arm(token);
        }
    }

    void answered(std::uint64_t token, const bundle_ask& ask,
                  error_code failure, const api_message& reply)
    {
        if (!pending_.contains(token))
            return;
        // A "timeout" of the runner means the longest wait has passed.
        if (failure)
        {
            complete(token, refused("the plugin did not prepare the section"));
            return;
        }
        auto result = decode_as<bundle_result_message>(reply);
        if (!result)
        {
            complete(token,
                     refused("the plugin's answer is not a list of files"));
            return;
        }
        boost::asio::post(
            slow_,
            [alive = alive_, executor = context_.executor, this, token,
             directory = context_.data_directory, rules = rules_, ask,
             files = std::move(result->files)]()
            {
                bundle_outcome out = read_section(directory, rules, ask, files);
                boost::asio::post(
                    executor,
                    [alive, this, token, out = std::move(out)]() mutable
                    {
                        if (*alive)
                            complete(token, std::move(out));
                    });
            });
    }

    /// Calls the handler of a request, once.
    void complete(std::uint64_t token, bundle_outcome outcome)
    {
        const auto found = pending_.find(token);
        if (found == pending_.end())
            return;
        bundle_done done = std::move(found->second.done);
        found->second.timer->cancel();
        pending_.erase(found);
        done(std::move(outcome));
    }

    void complete_all(const std::string& why)
    {
        auto ending = std::move(pending_);
        pending_.clear();
        for (auto& [token, wait] : ending)
        {
            wait.timer->cancel();
            wait.done(refused(why));
        }
    }

    extension_context context_;
    boost::asio::any_io_executor slow_;
    section_rules rules_;
    bundle_waits waits_;
    /// False once this object has gone.  Read and written on the service's
    /// strand only.
    std::shared_ptr<bool> alive_;
    std::map<std::uint64_t, waiting> pending_;
    std::uint64_t tokens_ = 0;
};

} // namespace

std::unique_ptr<bundle_point>
make_bundle_point(const extension_context& context,
                  boost::asio::any_io_executor slow,
                  std::vector<std::string> reserved_ids, bundle_waits waits)
{
    return std::make_unique<bundle_point_impl>(context, std::move(slow),
                                               std::move(reserved_ids), waits);
}

} // namespace vss::plugin::host
