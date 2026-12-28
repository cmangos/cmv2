// SPDX-License-Identifier: MIT
#include "CommandLine.h"

#include <cm/paths/Paths.h>

#include <format>
#include <optional>

namespace cm::app
{

namespace
{

constexpr std::string_view usage = "usage: cm [--data <dir>] [--logs <dir>]\n"
                                   "       cm login|store|social [--data <dir>]\n"
                                   "       cm --help | --version\n"
                                   "\n"
                                   "A World of Warcraft server. Early work: its processes start, and wait for something to do.\n"
                                   "\n"
                                   "Without a role, cm starts the login service, the store and the social service, watches them, and\n"
                                   "stops them when it is stopped (Ctrl-C). With one, it is this service alone.\n"
                                   "\n"
                                   "  --data <dir>   its databases, keys and logs (default: the folder data, beside the program)\n"
                                   "  --logs <dir>   where the logs go from now on (default: logs, in the data)\n"
                                   "\n"
                                   "A relative folder is read from the folder of the program.\n";

Answer wrong(std::string const& why)
{
    return {.text = std::format("cm: {}\n\n{}", why, usage), .is_error = true, .exit_code = 2}; // the usual code
}

std::optional<link::ProcessKind> role(std::string_view word)
{
    for (auto const kind : {link::ProcessKind::login, link::ProcessKind::store, link::ProcessKind::social})
        if (word == link::to_string(kind))
            return kind;
    return std::nullopt;
}

} // namespace

Asked parse(std::span<std::string const> arguments)
{
    std::optional<link::ProcessKind> kind;
    std::optional<std::string> data;
    std::optional<std::string> logs;
    bool supervised = false;
    for (std::size_t i = 0; i < arguments.size(); ++i)
    {
        std::string_view const word = arguments[i];
        if (word == "--help" || word == "-h")
            return Answer{.text = std::string{usage}};
        if (word == "--version" && arguments.size() == 1)
            return Answer{.text = "cm " CM_VERSION "\n"};
        if (word == "--supervised")
        {
            supervised = true;
            continue;
        }
        if (auto const name = word.substr(0, word.find('=')); name == "--data" || name == "--logs")
        {
            auto& value = name == "--data" ? data : logs;
            if (value)
                return wrong(std::format("{} is given twice", name));
            if (name.size() < word.size())
                value = word.substr(name.size() + 1);
            else if (i + 1 < arguments.size())
                value = arguments[++i];
            if (!value || value->empty())
                return wrong(std::format("{} needs a folder", name));
            continue;
        }
        if (auto const found = role(word); found && !kind)
        {
            kind = found;
            continue;
        }
        return wrong(std::format("'{}' is not understood", word));
    }
    auto const path = [](std::optional<std::string> const& text) { return cm::paths::from_utf8(text.value_or("")); };
    if (kind)
    {
        if (logs)
            return wrong("--logs goes with the whole server, not with one service");
        return RunService{.kind = *kind, .data_dir = path(data), .supervised = supervised};
    }
    if (supervised)
        return wrong("--supervised goes with a service");
    return RunCentre{.data_dir = path(data), .log_dir = path(logs)};
}

} // namespace cm::app
