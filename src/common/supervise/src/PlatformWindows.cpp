// SPDX-License-Identifier: MIT
#include <cm/supervise/Platform.h>

#include "WindowsHandles.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include <psapi.h>

namespace cm::supervise
{

namespace
{

// The processes we launched. Holding one keeps its exit code, and its pid from being given to another.
struct Children
{
    std::mutex mutex;
    std::map<platform::Pid, Handle> handles;
};

Children& children()
{
    static Children all;
    return all;
}

std::uint64_t tag_of(HANDLE process) noexcept
{
    FILETIME created{};
    FILETIME ignored{};
    if (!::GetProcessTimes(process, &created, &ignored, &ignored, &ignored))
        return 0;
    return (std::uint64_t{created.dwHighDateTime} << 32U) | created.dwLowDateTime;
}

bool ended(HANDLE process) noexcept
{
    return ::WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
}

} // namespace

void keep_child(platform::Pid pid, Handle process)
{
    auto& all = children();
    std::lock_guard const lock{all.mutex};
    all.handles.insert_or_assign(pid, std::move(process));
}

} // namespace cm::supervise

namespace cm::supervise::platform
{

std::string host_name()
{
    std::array<char, 256> name{};
    auto size = static_cast<DWORD>(name.size());
    if (!::GetComputerNameExA(ComputerNameDnsHostname, name.data(), &size) || size == 0)
        return "localhost";
    return std::string{name.data(), size};
}

std::string os_description()
{
    // GetVersionEx answers what the manifest of the program says; this one, what the system is.
    using Function = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof info;
    auto const library = ::GetModuleHandleW(L"ntdll.dll");
    auto const address = library != nullptr ? ::GetProcAddress(library, "RtlGetVersion") : nullptr;
    if (address == nullptr || reinterpret_cast<Function>(reinterpret_cast<void*>(address))(&info) != 0)
        return "Windows";
    return std::format("Windows {}.{}.{}", info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber);
}

std::uint32_t cpu_threads() noexcept
{
    return std::max(1U, std::thread::hardware_concurrency());
}

Memory machine_memory()
{
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof status;
    if (!::GlobalMemoryStatusEx(&status))
        return {};
    return {status.ullTotalPhys >> 20U, status.ullAvailPhys >> 20U};
}

PortRange ephemeral_ports()
{
    // An administrator, or another program, may have changed it, and no function of the system says it: its command does. Two
    // numbers after a colon, whatever its language: the first port, and how many.
    PortRange range{49152, 65535}; // as installed
    std::unique_ptr<FILE, int (*)(FILE*)> const answer{::_popen("netsh int ipv4 show dynamicport tcp 2>nul", "r"), &::_pclose};
    if (!answer)
        return range;
    std::array<unsigned long, 2> numbers{};
    std::size_t found = 0;
    std::array<char, 256> line{};
    while (found < numbers.size() && std::fgets(line.data(), static_cast<int>(line.size()), answer.get()) != nullptr)
        if (char const* const colon = std::strrchr(line.data(), ':'); colon != nullptr)
            if (auto const number = std::strtoul(colon + 1, nullptr, 10); number != 0)
                numbers[found++] = number;
    auto const [first, count] = numbers;
    if (found == numbers.size() && first <= 65535 && count <= 65536 && first + count - 1 <= 65535)
        range = {static_cast<std::uint16_t>(first), static_cast<std::uint16_t>(first + count - 1)};
    return range;
}

std::optional<std::uint64_t> raise_open_files() noexcept
{
    return std::nullopt;
}

Pid own_pid() noexcept
{
    return ::GetCurrentProcessId();
}

std::optional<std::uint64_t> memory_use(Pid pid)
{
    // PROCESS_MEMORY_COUNTERS_EX2, which older kits do not have.
    struct Counters
    {
        PROCESS_MEMORY_COUNTERS_EX known;
        SIZE_T private_in_ram;
        ULONG64 shared_commit;
    };
    Handle const process{::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid)};
    if (!process || ended(process.get()))
        return std::nullopt;
    Counters counters{};
    auto* const out = reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
    if (::K32GetProcessMemoryInfo(process.get(), out, sizeof counters) && counters.private_in_ram != 0)
        return counters.private_in_ram; // what the Task Manager shows
    // An older Windows: its own memory, in RAM or not.
    counters = {};
    if (!::K32GetProcessMemoryInfo(process.get(), out, sizeof counters.known))
        return std::nullopt;
    return counters.known.PrivateUsage;
}

std::optional<std::uint64_t> process_tag(Pid pid)
{
    Handle const process{::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid)};
    if (!process || ended(process.get()))
        return std::nullopt;
    auto const tag = tag_of(process.get());
    return tag != 0 ? std::optional{tag} : std::nullopt;
}

ProcessCheck check_process(Pid pid, std::uint64_t tag)
{
    {
        auto& all = children();
        std::lock_guard const lock{all.mutex};
        if (auto const child = all.handles.find(pid); child != all.handles.end())
        {
            if (!ended(child->second.get()))
                return {Liveness::running, std::nullopt};
            DWORD code = 0;
            ::GetExitCodeProcess(child->second.get(), &code);
            all.handles.erase(child);
            return {Liveness::exited, static_cast<int>(code)};
        }
    }
    auto const now = process_tag(pid);
    if (!now || (tag != 0 && *now != tag))
        return {};
    return {Liveness::running, std::nullopt};
}

void kill_process(Pid pid) noexcept
{
    // The code of a crash: a process that is killed did not end well.
    Handle const process{::OpenProcess(PROCESS_TERMINATE, FALSE, pid)};
    if (process)
        ::TerminateProcess(process.get(), static_cast<UINT>(-9));
}

bool is_program(std::filesystem::path const& path)
{
    // The system has no right to run a file, but knows a program by what is inside.
    DWORD kind = 0;
    return ::GetBinaryTypeW(path.c_str(), &kind) != 0;
}

} // namespace cm::supervise::platform
