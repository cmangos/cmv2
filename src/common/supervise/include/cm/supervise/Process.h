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
#include <memory>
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
    // The input is given later, by Launched::input: the program waits for it. Nothing comes when that one goes first (whoever launched
    // it died, too).
    bool hold_input = false;
    // Where its standard output and its errors go: this file, at its end, made for its owner only when it is missing (its
    // directory must exist). What a process writes as it dies is kept there, even while its supervisor is away. Empty: the
    // same places as ours.
    std::filesystem::path output;
};

// What a launched program waits for.
class HeldInput
{
public:
    HeldInput() = default;
    HeldInput(HeldInput const&) = delete;
    HeldInput& operator=(HeldInput const&) = delete;
    virtual ~HeldInput() = default; // not given: the program reads the end of the file, and nothing before it
    // Once. That the program is gone is not an error: whoever watches it sees that.
    [[nodiscard]] virtual cm::expected<void, std::string> give() = 0;
};

struct Launched
{
    platform::Pid pid = 0;
    std::uint64_t tag = 0; // platform::process_tag
    std::shared_ptr<HeldInput> input{}; // NOLINT(readability-redundant-member-init): only with LaunchSpec::hold_input
};

// An error when the program cannot be started: it does not exist, may not be run...
[[nodiscard]] cm::expected<Launched, std::string> launch(LaunchSpec const& spec);

} // namespace cm::supervise
