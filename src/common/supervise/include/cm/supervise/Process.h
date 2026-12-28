// SPDX-License-Identifier: MIT
// Launching a program that outlives the one that launches it: apart from its terminal (Ctrl-C there does not reach it), with
// none of its open files, its launch details on its standard input, then the end of the file.
//
// Nothing is waited for here: platform::check_process watches the process, the same way for one that was launched and for one
// found again after a restart.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/supervise/Platform.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cm::supervise
{

inline constexpr std::size_t max_launch_input = 32 * std::size_t{1024}; // what a pipe holds on every system, as a rule

struct LaunchSpec
{
    std::filesystem::path program;
    std::vector<std::string> arguments; // UTF-8, without the name of the program
    std::filesystem::path working_dir;
    std::string input; // on its standard input; max_launch_input at most
    // Where its standard output and its errors go: this file, at its end, made for its owner only when it is missing (its
    // directory must exist). What a process writes as it dies is kept there, even while its supervisor is away. Empty: the
    // same places as ours.
    std::filesystem::path output;
};

struct Launched
{
    platform::Pid pid = 0;
    std::uint64_t tag = 0; // platform::process_tag
};

// An error when the program cannot be started: it does not exist, may not be run...
[[nodiscard]] cm::expected<Launched, std::string> launch(LaunchSpec const& spec);

} // namespace cm::supervise
