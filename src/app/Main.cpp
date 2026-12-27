// SPDX-License-Identifier: MIT
#include "CommandLine.h"

#include <cstdio>
#include <exception>
#include <string_view>
#include <vector>

int main(int argc, char** argv)
try
{
    std::vector<std::string_view> const arguments(argv + (argc > 0 ? 1 : 0), argv + argc);
    auto const answer = cm::app::answer(arguments);
    static_cast<void>(std::fputs(answer.text.c_str(), answer.is_error ? stderr : stdout));
    return answer.exit_code;
}
catch (std::exception const& error)
{
    static_cast<void>(std::fprintf(stderr, "cm: %s\n", error.what()));
    return 1;
}
