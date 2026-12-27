// SPDX-License-Identifier: MIT
#include "CommandLine.h"

#include <format>

namespace cm::app
{

namespace
{

constexpr std::string_view usage = "usage: cm [--help | --version]\n"
                                   "\n"
                                   "A World of Warcraft server. Early work: there is nothing to run yet.\n";

// The usual exit code of a command line that is not understood.
constexpr int bad_usage = 2;

} // namespace

Answer answer(std::span<std::string_view const> arguments)
{
    if (arguments.empty())
        return {.text = std::string{usage}};
    if (arguments.size() > 1)
        return {.text = std::format("cm: unexpected argument '{}'\n\n{}", arguments[1], usage),
            .is_error = true,
            .exit_code = bad_usage};
    if (arguments[0] == "--help" || arguments[0] == "-h")
        return {.text = std::string{usage}};
    if (arguments[0] == "--version")
        return {.text = "cm " CM_VERSION "\n"};
    return {.text = std::format("cm: unknown argument '{}'\n\n{}", arguments[0], usage),
        .is_error = true,
        .exit_code = bad_usage};
}

} // namespace cm::app
