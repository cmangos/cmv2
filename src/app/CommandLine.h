// SPDX-License-Identifier: MIT
// What `cm` is asked on its command line.
#pragma once

#include <cm/admin/Services.h>
#include <cm/link/msg/Supervision.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace cm::app
{

// Something to say, then the end of the program.
struct Answer
{
    std::string text;
    bool is_error = false; // goes to stderr
    int exit_code = 0;
};

// `cm`: the whole centre.
struct RunCentre
{
    std::filesystem::path data_dir; // empty: the default one
    std::filesystem::path log_dir;  // empty: as it was set
};

// `cm login`, `cm store`, `cm social`, `cm web`: one service, launched by the supervisor (supervised) or by hand.
struct RunService
{
    link::ProcessKind kind = link::ProcessKind::store;
    std::filesystem::path data_dir;
    bool supervised = false;
};

// `cm status`, `cm service restart store`, `cm help`...: a command (cli/Cli.h).
struct RunCommand
{
    std::vector<std::string> words;
    std::filesystem::path data_dir;
    std::optional<admin::Service> service;
    bool json = false;
};

// A service's name alone is the service (cm store); with more words, it is a command (cm store leases).
using Asked = std::variant<Answer, RunCentre, RunService, RunCommand>;

// `arguments`: UTF-8, without the name of the program.
[[nodiscard]] Asked parse(std::span<std::string const> arguments);

} // namespace cm::app
