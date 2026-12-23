//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The examples on the user's pages, read as the program reads them.  A person
// copies a `vss_cli` line or a JSON block from the guide and expects it to
// work, so every such line is given to the command line parser of `vss_cli`,
// and every setup and `respond` script is given to the reader the program
// uses.  The end-to-end test run checked this by hand ("runs as written").
//
// What is checked:
//
// - Each `vss_cli` example in a code span or a code block names a command
//   that `vss_cli` has, and, for the commands whose options the program
//   parses itself, the words are accepted by that parser.
// - Each option in a usage line (`vss_cli capture <topology.json> --out=...`)
//   is an option of that command.
// - Each command in `vss_cli --help` is on the command line page.
// - Each JSON setup on the pages reads as a setup.  A block with only a port
//   or only a link is read inside a setup made around it.
// - Each `respond` script on the pages reads as a script.
//
// Nothing here opens a port, so the examples that name COM3 or a network
// address are checked on every system.
//

#include <vss/config/document.hpp>
#include <vss/studio/responder.hpp>

#include "command_line.hpp"

#include <boost/json.hpp>

#include "child_process.hpp"
#include "scratch_directory.hpp"
#include "test_framework.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using vss_test_support::child_process;
using vss_test_support::scratch_directory;

namespace
{

namespace fs = std::filesystem;
namespace json = boost::json;

constexpr std::chrono::milliseconds cli_limit{30000};

/// The commands of `vss_cli` that read their own options, so the shared
/// parser does not know them.  Their examples are checked for the command
/// word only.
constexpr std::array<std::string_view, 7> own_parser_commands{
    "agent", "control", "debug", "licence", "mcp", "permissions", "plugin"};

/// One example taken from a page, with where it is.
struct doc_example
{
    std::string where;
    std::string text;
};

fs::path docs_dir()
{
    return fs::path(VSS_DOCS_DIR);
}

std::string read_file(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.is_open());
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

std::vector<std::string> split_lines(const std::string& text)
{
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

bool starts_with(std::string_view text, std::string_view prefix)
{
    return text.substr(0, prefix.size()) == prefix;
}

std::string trim(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    const auto last = text.find_last_not_of(" \t");
    return std::string(text.substr(first, last - first + 1));
}

/// The pages a user reads for the command line and for setups: the user
/// guide, the scenario recipes and the pages they link to for commands.
std::vector<fs::path> user_pages()
{
    std::vector<fs::path> pages;
    for (const auto& entry : fs::directory_iterator(docs_dir() / "user-guide"))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".md")
            pages.push_back(entry.path());
    }
    std::sort(pages.begin(), pages.end());
    pages.push_back(docs_dir() / "scenarios.md");
    pages.push_back(docs_dir() / "posix-virtual-ports.md");
    pages.push_back(docs_dir() / "control-how-to.md");
    return pages;
}

std::string where(const fs::path& page, std::size_t line)
{
    return fs::relative(page, docs_dir()).generic_string() + ":" +
           std::to_string(line);
}

/// Drops a shell comment (`# ...` after a space) that is not in quotes.
std::string without_comment(std::string_view text)
{
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '"')
            quoted = !quoted;
        else if (!quoted && text[i] == '#' && i > 0 && text[i - 1] == ' ')
            return trim(text.substr(0, i));
    }
    return trim(text);
}

/// The `vss_cli` lines of a page: each code span that starts with `vss_cli `
/// outside a code block, and each line of a code block that does.  A line of
/// a block that follows a `vss_cli` line and starts with spaces continues it,
/// as a usage line that is too long for one line does.
std::vector<doc_example> cli_examples(const fs::path& page)
{
    std::vector<doc_example> found;
    const auto lines = split_lines(read_file(page));
    bool in_block = false;
    bool json_block = false;
    bool continuing = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        const std::string stripped = trim(line);
        if (starts_with(stripped, "```"))
        {
            in_block = !in_block;
            json_block = in_block && starts_with(stripped, "```json");
            continuing = false;
            continue;
        }
        if (in_block)
        {
            if (json_block)
                continue;
            if (starts_with(stripped, "vss_cli "))
            {
                found.push_back(
                    {where(page, i + 1), without_comment(stripped)});
                continuing = true;
            }
            else if (continuing && !line.empty() &&
                     (line.front() == ' ' || line.front() == '\t'))
            {
                found.back().text += " " + without_comment(stripped);
            }
            else
            {
                continuing = false;
            }
            continue;
        }

        // Code spans outside a block.  A span cannot hold a backtick, so the
        // text between two backticks is one span.
        std::size_t at = 0;
        while (true)
        {
            const auto open = line.find('`', at);
            if (open == std::string::npos)
                break;
            const auto close = line.find('`', open + 1);
            if (close == std::string::npos)
                break;
            const std::string span = line.substr(open + 1, close - open - 1);
            if (starts_with(span, "vss_cli "))
                found.push_back({where(page, i + 1), without_comment(span)});
            at = close + 1;
        }
    }
    return found;
}

/// The words of an example, without the program name.  Double quotes group
/// words, as a shell does, and are dropped.
std::vector<std::string> words_of(std::string_view text)
{
    std::vector<std::string> words;
    std::string current;
    bool quoted = false;
    bool have_word = false;
    for (const char c : text)
    {
        if (c == '"')
        {
            quoted = !quoted;
            have_word = true;
        }
        else if (!quoted && (c == ' ' || c == '\t'))
        {
            if (have_word)
                words.push_back(current);
            current.clear();
            have_word = false;
        }
        else
        {
            current += c;
            have_word = true;
        }
    }
    if (have_word)
        words.push_back(current);
    if (!words.empty() && words.front() == "vss_cli")
        words.erase(words.begin());
    return words;
}

/// A usage line shows a form rather than an example: it has placeholders,
/// choices or optional parts.
bool is_usage(std::string_view text)
{
    for (const std::string_view mark : {"<", "[", "(", "\xE2\x80\xA6", "|"})
    {
        if (text.find(mark) != std::string_view::npos)
            return true;
    }
    return false;
}

/// Every `--name` in a usage line, without its value.
std::vector<std::string> option_names(std::string_view text)
{
    std::vector<std::string> names;
    std::size_t at = 0;
    while ((at = text.find("--", at)) != std::string_view::npos)
    {
        std::size_t end = at + 2;
        while (end < text.size() &&
               ((text[end] >= 'a' && text[end] <= 'z') || text[end] == '-'))
            ++end;
        if (end > at + 2)
            names.emplace_back(text.substr(at, end - at));
        at = end;
    }
    return names;
}

std::string joined(const std::vector<std::string>& problems)
{
    std::string text;
    for (const auto& problem : problems)
        text += "\n  " + problem;
    return text;
}

/// What is wrong with one example, or nothing.
std::optional<std::string> check_example(const doc_example& example)
{
    const auto words = words_of(example.text);
    if (words.empty())
        return example.where + ": no command after vss_cli";

    const std::string& command = words.front();
    if (command == "--help" || command == "-h" || command == "--version")
        return std::nullopt;

    const auto* spec = vss_cli::find_command_spec(command);
    if (spec == nullptr)
    {
        if (std::ranges::find(own_parser_commands, command) !=
            own_parser_commands.end())
            return std::nullopt;
        return example.where + ": `" + example.text +
               "` names a command vss_cli does not have";
    }

    if (is_usage(example.text))
    {
        for (const auto& name : option_names(example.text))
        {
            const auto parsed =
                vss_cli::parse_arguments(*spec, {command, name});
            if (starts_with(parsed.error, "unknown option"))
            {
                std::string problem = example.where;
                problem.append(": `").append(command).append(
                    "` has no option ");
                problem.append(name);
                return problem;
            }
        }
        return std::nullopt;
    }

    const auto parsed = vss_cli::parse_arguments(*spec, words);
    if (!parsed.ok())
        return example.where + ": `" + example.text + "`: " + parsed.error;
    return std::nullopt;
}

/// One fenced JSON block, as text.
struct json_block
{
    std::string where;
    std::string text;
};

std::vector<json_block> json_blocks(const fs::path& page)
{
    std::vector<json_block> found;
    const auto lines = split_lines(read_file(page));
    bool in_block = false;
    bool collecting = false;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string stripped = trim(lines[i]);
        if (starts_with(stripped, "```"))
        {
            if (!in_block && starts_with(stripped, "```json"))
            {
                found.push_back({where(page, i + 1), {}});
                collecting = true;
            }
            else
            {
                collecting = false;
            }
            in_block = !in_block;
            continue;
        }
        if (collecting)
            found.back().text += lines[i] + "\n";
    }
    return found;
}

/// A port for each name a link uses, so that a link on its own can be read
/// inside a setup.
json::array ports_for_link(const json::object& link)
{
    std::set<std::string> names;
    for (const char* key : {"sources", "targets", "members"})
    {
        if (const auto* list = link.if_contains(key); list && list->is_array())
        {
            for (const auto& name : list->as_array())
            {
                if (name.is_string())
                    names.insert(std::string(name.as_string()));
            }
        }
    }
    json::array ports;
    for (const auto& name : names)
        ports.push_back(json::object{{"name", name}, {"kind", "virtual"}});
    return ports;
}

/// What kind of example a JSON block is.
enum class block_kind
{
    setup,
    port,
    link,
    script,
    other,
};

block_kind kind_of(const json::object& object)
{
    if (object.contains("ports"))
        return block_kind::setup;
    if (object.contains("rules") || object.contains("poll"))
        return block_kind::script;
    if (object.contains("mode"))
        return block_kind::link;
    if (object.contains("kind") && object.contains("name"))
        return block_kind::port;
    return block_kind::other;
}

/// What is wrong with one block, or nothing.  `kinds` counts what was read.
std::optional<std::string> check_block(const json_block& block,
                                       std::vector<block_kind>& kinds)
{
    boost::system::error_code ec;
    const json::value value = json::parse(block.text, ec);
    if (ec)
        return block.where + ": not JSON: " + ec.message();
    if (!value.is_object())
        return std::nullopt;
    const json::object& object = value.as_object();

    const block_kind kind = kind_of(object);
    kinds.push_back(kind);
    std::string problem;
    switch (kind)
    {
    case block_kind::setup:
        if (!vss::config::from_json(block.text, problem))
            return block.where + ": the setup does not read: " + problem;
        return std::nullopt;
    case block_kind::port:
    {
        const json::object setup{{"version", 1},
                                 {"ports", json::array{object}},
                                 {"links", json::array{}}};
        if (!vss::config::from_json(json::serialize(setup), problem))
            return block.where +
                   ": the port does not read in a setup: " + problem;
        return std::nullopt;
    }
    case block_kind::link:
    {
        const json::object setup{{"version", 1},
                                 {"ports", ports_for_link(object)},
                                 {"links", json::array{object}}};
        if (!vss::config::from_json(json::serialize(setup), problem))
            return block.where +
                   ": the link does not read in a setup: " + problem;
        return std::nullopt;
    }
    case block_kind::script:
        if (!vss::parse_responder_script(block.text, &problem))
            return block.where +
                   ": the respond script does not read: " + problem;
        return std::nullopt;
    case block_kind::other:
        break;
    }
    return std::nullopt;
}

std::size_t count_of(const std::vector<block_kind>& kinds, block_kind kind)
{
    return static_cast<std::size_t>(
        std::count(kinds.begin(), kinds.end(), kind));
}

/// The commands `vss_cli --help` lists: the first word after `vss_cli` on
/// each line that starts with it, other than an option.
std::set<std::string> help_commands(const std::string& help)
{
    std::set<std::string> commands;
    for (const auto& line : split_lines(help))
    {
        const std::string stripped = trim(line);
        if (!starts_with(stripped, "vss_cli "))
            continue;
        const auto words = words_of(stripped);
        if (!words.empty() && !starts_with(words.front(), "-"))
            commands.insert(words.front());
    }
    return commands;
}

} // namespace

TEST_CASE("docs: every vss_cli example on the user's pages is a command "
          "line vss_cli takes")
{
    std::vector<std::string> problems;
    std::size_t checked = 0;
    for (const auto& page : user_pages())
    {
        for (const auto& example : cli_examples(page))
        {
            ++checked;
            if (auto problem = check_example(example))
                problems.push_back(*problem);
        }
    }
    // The command line page alone has more than twenty; a parser that finds
    // none is broken, not passing.
    REQUIRE(checked > 50);
    REQUIRE_EQ(joined(problems), std::string{});
}

TEST_CASE("docs: every command vss_cli --help lists is on the command line "
          "page, with the options it takes")
{
    scratch_directory scratch;
    const fs::path error_file = scratch.path() / "stderr.txt";
    child_process child(VSS_CLI_PROGRAM, {"--help"}, error_file.string());
    const std::string help = child.read_all(cli_limit);
    const auto code = child.wait(cli_limit);
    REQUIRE(code.has_value());
    REQUIRE_EQ(*code, 0);

    const auto listed = help_commands(help);
    REQUIRE(listed.size() > 10);

    std::set<std::string> documented;
    for (const auto& example :
         cli_examples(docs_dir() / "user-guide" / "command-line.md"))
    {
        const auto words = words_of(example.text);
        if (!words.empty())
            documented.insert(words.front());
    }

    std::vector<std::string> problems;
    for (const auto& command : listed)
    {
        if (!documented.contains(command))
            problems.push_back("`vss_cli " + command +
                               "` is in --help but not on "
                               "user-guide/command-line.md");
    }

    // The usage lines of the help are checked as the usage lines of the
    // pages are, so the help names no option the parser refuses.
    std::size_t help_line = 0;
    for (const auto& line : split_lines(help))
    {
        ++help_line;
        const std::string stripped = trim(line);
        if (!starts_with(stripped, "vss_cli "))
            continue;
        const doc_example example{
            "vss_cli --help line " + std::to_string(help_line), stripped};
        if (auto problem = check_example(example))
            problems.push_back(*problem);
    }
    REQUIRE_EQ(joined(problems), std::string{});
}

TEST_CASE("docs: every setup, port, link and respond script on the user's "
          "pages reads")
{
    std::vector<std::string> problems;
    std::vector<block_kind> kinds;
    for (const auto& page : user_pages())
    {
        for (const auto& block : json_blocks(page))
        {
            if (auto problem = check_block(block, kinds))
                problems.push_back(*problem);
        }
    }
    REQUIRE_EQ(joined(problems), std::string{});
    // The pages have several of each; a reader that finds none of a kind has
    // stopped looking.
    REQUIRE(count_of(kinds, block_kind::setup) >= 4);
    REQUIRE(count_of(kinds, block_kind::link) >= 3);
    REQUIRE(count_of(kinds, block_kind::port) >= 2);
    REQUIRE(count_of(kinds, block_kind::script) >= 2);
}
