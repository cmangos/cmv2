// SPDX-License-Identifier: MIT
// What a supervisor asks of the operating system: the machine, the processes. One file per system: PlatformPosix.cpp (Linux,
// macOS), PlatformWindows.cpp. Nothing here asks a process to stop: kill_process is the last resort.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace cm::supervise::platform
{

using Pid = std::uint32_t;

// ---- The machine ----

[[nodiscard]] std::string host_name();
[[nodiscard]] std::string os_description(); // "Linux 6.12.0", "Windows 10.0.19045"
[[nodiscard]] std::uint32_t cpu_threads() noexcept;

struct Memory
{
    std::uint64_t total_mb = 0;
    std::uint64_t available_mb = 0;
};
[[nodiscard]] Memory machine_memory();

// The ports the system gives by itself (to the connections that go out, to who listens on port 0), first and last included:
// no server should have one of them for its own.
struct PortRange
{
    std::uint16_t first = 0;
    std::uint16_t last = 0;

    [[nodiscard]] bool contains(std::uint16_t port) const noexcept { return port >= first && port <= last; }
};
[[nodiscard]] PortRange ephemeral_ports();

// How many files this process may have open at once, raised as far as the system lets it (a connection is one). Nothing: no such
// limit there.
std::optional<std::uint64_t> raise_open_files() noexcept;

// ---- Processes ----

[[nodiscard]] Pid own_pid() noexcept;

// The memory a process takes in RAM, in bytes: what is its own, and on Linux its share of what others have too. The services are
// one program: with all that each has in RAM, its code would be counted once for each of them. Linux walks through the memory of
// the process: some 3 ms for 1 GB. Nothing when it is gone.
[[nodiscard]] std::optional<std::uint64_t> memory_use(Pid pid);
// The same in MB, for a status: rounded up, one that runs is never 0.
[[nodiscard]] constexpr std::uint64_t to_mb(std::uint64_t bytes) noexcept { return (bytes + (std::uint64_t{1} << 20U) - 1) >> 20U; }

// A number that tells a process from a later one with the same pid (the time it started). Nothing when it is gone.
[[nodiscard]] std::optional<std::uint64_t> process_tag(Pid pid);

enum class Liveness : std::uint8_t
{
    running,
    exited, // launched by us: exit_code says how it ended
    gone,   // not, or no longer, the process we knew: it ended while we were not there, or its pid is another's
};

struct ProcessCheck
{
    Liveness liveness = Liveness::gone;
    std::optional<int> exit_code; // exited. Negative after a crash: minus the signal, or the code of Windows (0xC0000005...)
};

// Whether the process `pid` (with this tag; 0: any) still runs. The end of one we launched is told once.
[[nodiscard]] ProcessCheck check_process(Pid pid, std::uint64_t tag);

// Ends it at once, without asking.
void kill_process(Pid pid) noexcept;

// A file that may be run, as far as one can say without running it.
[[nodiscard]] bool is_program(std::filesystem::path const& path);

} // namespace cm::supervise::platform
