//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/file_point.hpp>

#include <vss/plugin/api_message.hpp>
#include <vss/plugin/protocol.hpp>

#include <boost/asio/post.hpp>
#include <boost/asio/strand.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>
#include <utility>

namespace vss::plugin::host
{

namespace
{

namespace fs = std::filesystem;

/// The paths of the API are UTF-8 on every system.
fs::path path_of(const std::string& text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

struct open_file
{
    std::fstream stream;
    bool writes = false;
    std::uint64_t size = 0;
    /// Of a file to write: where the bytes go, and the name they get.
    fs::path part;
    fs::path target;
};

/// What the handler and its work on the slow executor share.  `files` is only
/// touched there, on `slow`, one call at a time.
struct file_state
{
    file_state(const extension_context& context,
               const boost::asio::any_io_executor& executor)
        : home(context.executor), link(context.link),
          slow(boost::asio::make_strand(executor))
    {
    }

    ~file_state() { drop_all(); }
    file_state(const file_state&) = delete;
    file_state& operator=(const file_state&) = delete;

    void answer(std::uint64_t id, api_message message) const
    {
        boost::asio::post(home,
                          [link = link, id, message = std::move(message)]
                          {
                              if (link.answer)
                                  link.answer(id, message);
                          });
    }

    void refuse(std::uint64_t id, api_errc code, const std::string& text) const
    {
        answer(id, error_answer(code, text));
    }

    template <class M> void answer_with(std::uint64_t id, const M& body) const
    {
        auto written = encode_as(body, id);
        if (written)
            answer(id, std::move(*written));
        else
            refuse(id, api_errc::refused, "the answer could not be written");
    }

    void drop(open_file& file) const
    {
        file.stream.close();
        std::error_code ignored;
        if (file.writes)
            fs::remove(file.part, ignored);
    }

    void drop_all()
    {
        for (auto& [number, file] : files)
            drop(file);
        files.clear();
    }

    const boost::asio::any_io_executor home;
    const plugin_link link;
    const boost::asio::strand<boost::asio::any_io_executor> slow;
    std::map<std::uint64_t, open_file> files;
    std::uint64_t next = 1;
};

void open_one(file_state& state, std::uint64_t id,
              const file_open_message& asked)
{
    if (state.files.size() >= max_open_files)
    {
        state.refuse(id, api_errc::busy, "too many files are open");
        return;
    }
    fs::path path = path_of(asked.path);
    if (!asked.name.empty())
        path /= path_of(asked.name);
    open_file file;
    std::error_code ec;
    if (asked.access == file_access::read)
    {
        if (!fs::is_regular_file(path, ec))
        {
            state.refuse(id, api_errc::refused, "there is no such file");
            return;
        }
        file.size = fs::file_size(path, ec);
        if (ec || file.size > max_chosen_file)
        {
            state.refuse(id, api_errc::refused, "the file is too large");
            return;
        }
        file.stream.open(path, std::ios::in | std::ios::binary);
    }
    else
    {
        if (fs::exists(path, ec) && !fs::is_regular_file(path, ec))
        {
            state.refuse(id, api_errc::refused, "this is not a file");
            return;
        }
        file.writes = true;
        file.target = path;
        file.part = path;
        file.part += ".vss-part";
        // Another write of the same file is under way.
        for (const auto& [number, other] : state.files)
        {
            if (other.writes && other.part == file.part)
            {
                state.refuse(id, api_errc::busy, "the file is being written");
                return;
            }
        }
        file.stream.open(file.part,
                         std::ios::out | std::ios::binary | std::ios::trunc);
    }
    if (!file.stream)
    {
        state.refuse(id, api_errc::refused, "the file could not be opened");
        return;
    }
    file_opened_message opened;
    opened.file = state.next++;
    opened.size = file.size;
    state.files.emplace(opened.file, std::move(file));
    state.answer_with(id, opened);
}

void read_part(file_state& state, std::uint64_t id,
               const file_read_message& asked)
{
    const auto found = state.files.find(asked.file);
    if (found == state.files.end() || found->second.writes)
    {
        state.refuse(id, api_errc::refused, "no such file is open to read");
        return;
    }
    open_file& file = found->second;
    file_data_message part;
    if (asked.offset < file.size)
    {
        part.data.resize(static_cast<std::size_t>(
            std::min<std::uint64_t>(asked.size, file.size - asked.offset)));
        file.stream.clear();
        file.stream.seekg(static_cast<std::streamoff>(asked.offset));
        file.stream.read(reinterpret_cast<char*>(part.data.data()),
                         static_cast<std::streamsize>(part.data.size()));
        if (!file.stream)
        {
            state.refuse(id, api_errc::refused, "the file could not be read");
            return;
        }
    }
    state.answer_with(id, part);
}

void write_part(file_state& state, std::uint64_t id,
                const file_write_message& asked)
{
    const auto found = state.files.find(asked.file);
    if (found == state.files.end() || !found->second.writes)
    {
        state.refuse(id, api_errc::refused, "no such file is open to write");
        return;
    }
    open_file& file = found->second;
    if (file.size + asked.data.size() > max_chosen_file)
    {
        state.refuse(id, api_errc::refused, "the file would be too large");
        return;
    }
    file.stream.write(reinterpret_cast<const char*>(asked.data.data()),
                      static_cast<std::streamsize>(asked.data.size()));
    if (!file.stream)
    {
        state.refuse(id, api_errc::refused, "the file could not be written");
        return;
    }
    file.size += asked.data.size();
    state.answer(id, ok_answer());
}

void close_one(file_state& state, std::uint64_t id,
               const file_close_message& asked)
{
    const auto found = state.files.find(asked.file);
    if (found == state.files.end())
    {
        state.refuse(id, api_errc::refused, "no such file is open");
        return;
    }
    open_file file = std::move(found->second);
    state.files.erase(found);
    if (!file.writes || !asked.commit)
    {
        state.drop(file);
        state.answer(id, ok_answer());
        return;
    }
    file.stream.close();
    bool good = !file.stream.fail();
    std::error_code ec;
    if (good)
    {
        fs::rename(file.part, file.target, ec);
        good = !ec;
    }
    if (good)
    {
        state.answer(id, ok_answer());
        return;
    }
    state.drop(file);
    state.refuse(id, api_errc::refused, "the file could not be written");
}

class file_point final : public extension_handler
{
public:
    file_point(const extension_context& context,
               std::shared_ptr<chosen_paths> chosen,
               const boost::asio::any_io_executor& slow)
        : context_(context), chosen_(std::move(chosen)),
          state_(std::make_shared<file_state>(context, slow))
    {
    }

    ~file_point() override
    {
        try
        {
            drop_files();
        }
        catch (...)
        {
            // best effort: nobody is left to tell.
        }
    }

    bool take(const api_message& message) override
    {
        if (message.op == file_open_message::op())
            return hand<file_open_message>(
                message, open_one, [this](const file_open_message& asked)
                { return may_open(asked); });
        if (message.op == file_read_message::op())
            return hand<file_read_message>(message, read_part);
        if (message.op == file_write_message::op())
            return hand<file_write_message>(message, write_part);
        if (message.op == file_close_message::op())
            return hand<file_close_message>(message, close_one);
        return false;
    }

    void plugin_gone() override
    {
        chosen_->clear();
        drop_files();
    }

private:
    void drop_files()
    {
        boost::asio::post(state_->slow,
                          [state = state_] { state->drop_all(); });
    }

    /// `success` when the plugin may open what it asks for.
    api_errc may_open(const file_open_message& asked) const
    {
        if (!context_.may(asked.access == file_access::read
                              ? permission::fs_read
                              : permission::fs_write))
            return api_errc::not_granted;
        return chosen_->has(asked.path, asked.access, !asked.name.empty())
                   ? api_errc::success
                   : api_errc::refused;
    }

    template <class M, class Work>
    bool hand(
        const api_message& message, Work work,
        const std::function<api_errc(const M&)>& allowed = [](const M&)
        { return api_errc::success; })
    {
        std::string problem;
        auto asked = decode_as<M>(message, &problem);
        if (!asked)
        {
            if (message.id != 0)
                context_.link.answer(
                    message.id, error_answer(api_errc::bad_request, problem));
            return true;
        }
        if (const api_errc code = allowed(*asked); code != api_errc::success)
        {
            context_.link.answer(
                message.id,
                error_answer(code, code == api_errc::not_granted
                                       ? "the plugin may not use files"
                                       : "the user did not pick this path"));
            return true;
        }
        boost::asio::post(state_->slow, [state = state_, id = message.id,
                                         asked = std::move(*asked), work]
                          { work(*state, id, asked); });
        return true;
    }

    extension_context context_;
    std::shared_ptr<chosen_paths> chosen_;
    std::shared_ptr<file_state> state_;
};

} // namespace

void chosen_paths::add(std::string path, file_access access, bool folder)
{
    chosen one{std::move(path), access, folder};
    if (!one.path.empty() && std::ranges::find(paths_, one) == paths_.end())
        paths_.push_back(std::move(one));
}

bool chosen_paths::has(const std::string& path, file_access access,
                       bool folder) const noexcept
{
    return std::ranges::any_of(paths_,
                               [&](const chosen& one) {
                                   return one.access == access &&
                                          one.folder == folder &&
                                          one.path == path;
                               });
}

std::unique_ptr<extension_handler>
make_file_point(const extension_context& context,
                std::shared_ptr<chosen_paths> chosen,
                const boost::asio::any_io_executor& slow)
{
    return std::make_unique<file_point>(context, std::move(chosen), slow);
}

} // namespace vss::plugin::host
