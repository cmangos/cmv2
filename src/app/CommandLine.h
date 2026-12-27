// SPDX-License-Identifier: MIT
// What is asked of cm on its command line.
#pragma once

#include <span>
#include <string>
#include <string_view>

namespace cm::app
{

// What to print, where, and the exit code of the process.
struct Answer
{
    std::string text;
    bool is_error = false; // to stderr
    int exit_code = 0;
};

// `arguments`: without the name of the program.
[[nodiscard]] Answer answer(std::span<std::string_view const> arguments);

} // namespace cm::app
