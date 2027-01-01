//
// Copyright (c) 2027 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include "board_names.hpp"

#include <boost/json.hpp>

#include <fstream>
#include <iterator>
#include <utility>

namespace boards
{

namespace json = boost::json;

namespace
{

/// More than anyone names, and a limit for a file that grew by mistake.
constexpr std::size_t most_read = std::size_t{4} << 20;

std::string text_of(const json::object& in, const char* name)
{
    const json::value* const value = in.if_contains(name);
    const json::string* const text =
        value == nullptr ? nullptr : value->if_string();
    return text == nullptr ? std::string() : std::string(*text);
}

} // namespace

board_names::board_names(const std::filesystem::path& folder)
{
    if (folder.empty())
        return;
    file_ = folder / "boards.json";
    std::ifstream in(file_, std::ios::binary);
    if (!in)
        return;
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    boost::system::error_code failed;
    const json::value all = text.size() > most_read
                                ? json::value()
                                : json::parse(text, failed);
    const json::object* const root = all.if_object();
    if (failed || root == nullptr)
        return;
    const auto each_of = [root](const char* name, const auto& take)
    {
        const json::value* const part = root->if_contains(name);
        if (part == nullptr || !part->is_object())
            return;
        for (const auto& item : part->get_object())
            if (const json::object* const in_it = item.value().if_object())
                take(std::string(item.key()), *in_it);
    };
    each_of("devices",
            [this](std::string key, const json::object& value)
            {
                devices_[std::move(key)] = {
                    text_of(value, "name"), text_of(value, "chip"),
                    text_of(value, "mac"), text_of(value, "flash")};
            });
    each_of("boards", [this](std::string key, const json::object& value)
            { names_[std::move(key)] = text_of(value, "name"); });
}

known_board board_names::at(const std::string& identity) const
{
    const auto found = devices_.find(identity);
    if (found == devices_.end())
        return {};
    known_board out = found->second;
    if (const auto named = names_.find(out.mac);
        !out.mac.empty() && named != names_.end())
        out.name = named->second;
    return out;
}

void board_names::rename(const std::string& identity, const std::string& name)
{
    known_board& board = devices_[identity];
    board.name = name;
    if (!board.mac.empty())
        names_[board.mac] = name;
    save();
}

void board_names::identified(const std::string& identity, known_board board)
{
    const known_board before = at(identity);
    // Another board than last time does not take the name of that one.
    const bool same = before.mac.empty() ? before.chip.empty() ||
                                               before.chip == board.chip
                                         : before.mac == board.mac;
    board.name = same ? before.name : std::string();
    if (!board.mac.empty())
    {
        if (const auto named = names_.find(board.mac); named != names_.end())
            board.name = named->second;
        else if (!board.name.empty())
            names_[board.mac] = board.name;
    }
    if (before == board)
        return;
    devices_[identity] = std::move(board);
    save();
}

void board_names::save() const
{
    if (file_.empty())
        return;
    json::object devices;
    for (const auto& [identity, board] : devices_)
        devices[identity] = json::object{{"name", board.name},
                                         {"chip", board.chip},
                                         {"mac", board.mac},
                                         {"flash", board.flash}};
    json::object names;
    for (const auto& [mac, name] : names_)
        names[mac] = json::object{{"name", name}};
    const std::string text = json::serialize(
        json::object{{"devices", devices}, {"boards", names}});

    // Names are a convenience: when they can't be saved, the work goes on.
    std::filesystem::path fresh = file_;
    fresh += ".new";
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out)
            return;
    }
    std::error_code ignored;
    std::filesystem::rename(fresh, file_, ignored);
}

} // namespace boards
