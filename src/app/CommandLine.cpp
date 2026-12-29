// SPDX-License-Identifier: MIT
#include "CommandLine.h"

#include "cli/Cli.h"

#include <cm/paths/Paths.h>

#include <format>
#include <optional>
#include <utility>

namespace cm::app
{

namespace
{

Answer wrong(std::string const& why)
{
    return {.text = std::format("cm: {} (cm --help)\n", why), .is_error = true, .exit_code = 2}; // the usual code
}

std::optional<link::ProcessKind> role(std::string_view word)
{
    for (auto const kind : {link::ProcessKind::login, link::ProcessKind::store, link::ProcessKind::social, link::ProcessKind::web,
             link::ProcessKind::relay, link::ProcessKind::map})
        if (word == link::to_string(kind))
            return kind;
    return std::nullopt;
}

} // namespace

Asked parse(std::span<std::string const> arguments)
{
    if (arguments.size() == 1 && arguments.front() == "--version")
        return Answer{.text = "cm " CM_VERSION "\n"};

    // The options of every command, wherever they are; after "--", all are words.
    std::optional<std::string> data;
    std::optional<std::string> logs;
    std::optional<std::string> service;
    bool supervised = false;
    bool json = false;
    std::vector<std::string> words;
    for (std::size_t i = 0; i < arguments.size(); ++i)
    {
        std::string_view const word = arguments[i];
        if (word == "--")
        {
            words.insert(words.end(), arguments.begin() + static_cast<std::ptrdiff_t>(i), arguments.end());
            break;
        }
        if (word == "--supervised" || word == "--json")
        {
            (word == "--json" ? json : supervised) = true;
            continue;
        }
        auto const name = word.substr(0, word.find('='));
        auto* const value = name == "--data" ? &data : name == "--logs" ? &logs : name == "--service" ? &service : nullptr;
        if (value == nullptr)
        {
            words.emplace_back(word);
            continue;
        }
        if (*value)
            return wrong(std::format("{} is given twice", name));
        if (name.size() < word.size())
            *value = word.substr(name.size() + 1);
        else if (i + 1 < arguments.size())
            *value = arguments[++i];
        if (!*value || (*value)->empty())
            return wrong(std::format("{} needs a {}", name, value == &service ? "name" : "folder"));
    }

    auto const path = [](std::optional<std::string> const& text) { return cm::paths::from_utf8(text.value_or("")); };
    auto const kind = words.empty() ? std::nullopt : role(words.front());
    if (words.empty() || (kind && words.size() == 1))
    {
        if (json || service)
            return wrong("--json and --service go with a command");
        if (kind && logs)
            return wrong("--logs goes with the whole server, not with one service");
        if (kind)
            return RunService{.kind = *kind, .data_dir = path(data), .supervised = supervised};
        if (supervised)
            return wrong("--supervised goes with a service");
        return RunCentre{.data_dir = path(data), .log_dir = path(logs)};
    }

    if (!cli::is_command(words.front()))
    {
        if (!kind)
            return wrong(std::format("'{}' is not understood", words.front()));
        if (!cli::is_help(words[1])) // cm login --help
            return wrong(std::format("'{}' is not understood", words[1]));
    }
    if (logs || supervised)
        return wrong(std::format("{} does not go with a command", logs ? "--logs" : "--supervised"));
    RunCommand command{.words = std::move(words), .data_dir = path(data), .service = std::nullopt, .json = json};
    if (service)
    {
        command.service = admin::parse_service(*service);
        if (!command.service)
            return wrong(std::format("--service: supervisor, login, store, social, web, relay or map, not '{}'", *service));
    }
    return command;
}

} // namespace cm::app
