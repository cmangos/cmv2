// SPDX-License-Identifier: MIT
// The processes of Program.cpp, to be killed.
#pragma once

#include <cm/supervise/Process.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace cm::vault::test
{

namespace fs = std::filesystem;
using namespace std::chrono_literals;

// How many times (CM_VAULT_KILL_RUNS).
inline int runs()
{
    auto const* const given = std::getenv("CM_VAULT_KILL_RUNS");
    return given != nullptr ? std::max(1, std::atoi(given)) : 12;
}

inline void write_text(fs::path const& file, std::string const& text)
{
    std::ofstream{file, std::ios::binary} << text;
}

class Process
{
public:
    Process(fs::path const& dir, std::vector<std::string> arguments, fs::path const& program = CM_VAULT_PROGRAM)
    {
        supervise::LaunchSpec spec;
        spec.program = program;
        spec.arguments = std::move(arguments);
        spec.working_dir = dir;
        spec.output = dir / "output.txt";
        auto const launched = supervise::launch(spec);
        if (!launched) // not Boost.Test's: another thread than the one of the test may be here
            throw std::runtime_error{launched.error()};
        m_process = *launched;
    }
    ~Process()
    {
        if (!m_ended)
            kill();
    }
    Process(Process const&) = delete;
    Process& operator=(Process const&) = delete;

    void kill()
    {
        supervise::platform::kill_process(m_process.pid);
        (void)ended();
    }
    // Its exit code, once it ended.
    std::optional<int> ended(std::chrono::milliseconds limit = 30s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (std::chrono::steady_clock::now() < end)
        {
            auto const seen = supervise::platform::check_process(m_process.pid, m_process.tag);
            if (seen.liveness != supervise::platform::Liveness::running)
            {
                m_ended = true;
                return seen.exit_code.value_or(-1);
            }
            std::this_thread::sleep_for(1ms);
        }
        return std::nullopt;
    }

private:
    supervise::Launched m_process;
    bool m_ended = false;
};

} // namespace cm::vault::test
