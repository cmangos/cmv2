// SPDX-License-Identifier: MIT
// cm_extract: what the server and its administration page need of your own clients (Extract.h).
#include "extract/CommandLine.h"

#include "cli/Terminal.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <exception>
#include <string>
#include <variant>
#include <vector>

namespace
{

std::atomic<bool> stop_asked{false};
static_assert(std::atomic<bool>::is_always_lock_free); // written by a signal

extern "C" void on_signal(int signal)
{
    stop_asked = true;
    static_cast<void>(std::signal(signal, SIG_DFL)); // a second one ends it at once: the next run goes on all the same
}

int run(std::vector<std::string> const& arguments)
{
    auto asked = cm::extract::parse(arguments, cm::extract::all_parts());
    if (auto const* answer = std::get_if<cm::extract::Answer>(&asked))
    {
        cm::cli::put(answer->is_error ? stderr : stdout, answer->text);
        return answer->is_error ? 2 : 0;
    }
    auto& options = std::get<cm::extract::ExtractOptions>(asked);
    if (options.out.empty())
        options.out = cm::paths::executable_dir() / "data" / "client";
    options.say = [](std::string const& line) { cm::cli::put(stdout, line + "\n"); };
    options.stop = [] { return stop_asked.load(); };
    static_cast<void>(std::signal(SIGINT, on_signal));
    static_cast<void>(std::signal(SIGTERM, on_signal));
#ifdef _WIN32
    static_cast<void>(std::signal(SIGBREAK, on_signal));
#endif
    auto const done = cm::extract::extract(options, cm::extract::all_parts());
    if (!done)
    {
        cm::cli::put(stderr, "cm_extract: " + done.error() + "\n");
        return 1;
    }
    cm::cli::put(stdout, cm::extract::report(*done));
    if (stop_asked)
        return 130; // as the shells have it
    return std::ranges::any_of(*done, [](auto const& one) { return one.error.has_value(); }) ? 1 : 0;
}

int run_safely(std::vector<std::string> const& arguments) noexcept
{
    try
    {
        return run(arguments);
    }
    catch (std::exception const& error)
    {
        static_cast<void>(std::fprintf(stderr, "cm_extract: %s\n", error.what()));
        return 1;
    }
}

} // namespace

#ifdef _WIN32
// The words as Windows has them: the others would be in the language of the machine.
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i)
        arguments.push_back(cm::paths::to_utf8(argv[i]));
    return run_safely(arguments);
}
#else
int main(int argc, char** argv)
{
    return run_safely(std::vector<std::string>(argv + (argc > 0 ? 1 : 0), argv + argc));
}
#endif
