// SPDX-License-Identifier: MIT
#include <cm/supervise/Platform.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <fstream>
#include <limits>
#include <sstream>
#include <string_view>
#include <thread>

#include <sys/resource.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __APPLE__
#include <libproc.h>
#include <sys/syslimits.h>
#include <mach/mach.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#endif

namespace cm::supervise::platform
{

namespace
{

// 0 and negative numbers mean "a group of processes" to the system.
bool valid(Pid pid) noexcept
{
    return pid != 0 && pid <= static_cast<Pid>(std::numeric_limits<pid_t>::max());
}

pid_t native(Pid pid) noexcept
{
    return static_cast<pid_t>(pid);
}

#ifdef __APPLE__

template <class T>
std::optional<T> system_value(char const* name)
{
    T value{};
    std::size_t size = sizeof value;
    if (::sysctlbyname(name, &value, &size, nullptr, 0) != 0)
        return std::nullopt;
    return value;
}

#else

// The files of /proc have no size: read to the end.
std::string read_text(std::string const& path)
{
    std::ifstream in{path};
    std::ostringstream text;
    text << in.rdbuf();
    return std::move(text).str();
}

std::optional<std::uint64_t> to_number(std::string_view text)
{
    std::uint64_t value = 0;
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end == text.data())
        return std::nullopt;
    return value;
}

// The number of the line "Key:   value kB".
std::optional<std::uint64_t> field(std::string_view text, std::string_view key)
{
    while (!text.empty())
    {
        auto const line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(line.size() + 1, text.size()));
        if (line.size() > key.size() && line.starts_with(key) && line[key.size()] == ':')
        {
            auto const start = line.find_first_of("0123456789", key.size());
            return start == std::string_view::npos ? std::nullopt : to_number(line.substr(start));
        }
    }
    return std::nullopt;
}

#endif

} // namespace

std::string host_name()
{
    std::array<char, 256> name{};
    if (::gethostname(name.data(), name.size() - 1) != 0 || name[0] == '\0')
        return "localhost";
    return name.data();
}

std::string os_description()
{
    utsname info{};
    if (::uname(&info) != 0)
        return "unknown";
    return std::string{info.sysname} + " " + info.release;
}

std::uint32_t cpu_threads() noexcept
{
    return std::max(1U, std::thread::hardware_concurrency());
}

Memory machine_memory()
{
    Memory memory;
#ifdef __APPLE__
    memory.total_mb = system_value<std::uint64_t>("hw.memsize").value_or(0) >> 20U;
    vm_statistics64_data_t pages{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    auto const host = ::mach_host_self();
    if (::host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&pages), &count) == KERN_SUCCESS)
        memory.available_mb =
            (std::uint64_t{pages.free_count} + pages.inactive_count) * static_cast<std::uint64_t>(::getpagesize()) >> 20U;
    ::mach_port_deallocate(mach_task_self(), host);
#else
    auto const text = read_text("/proc/meminfo");
    memory.total_mb = field(text, "MemTotal").value_or(0) / 1024;
    memory.available_mb = field(text, "MemAvailable").value_or(0) / 1024;
#endif
    return memory;
}

PortRange ephemeral_ports()
{
    unsigned first = 0;
    unsigned last = 0;
#ifdef __APPLE__
    PortRange const usual{49152, 65535};
    first = static_cast<unsigned>(system_value<int>("net.inet.ip.portrange.first").value_or(0));
    last = static_cast<unsigned>(system_value<int>("net.inet.ip.portrange.last").value_or(0));
#else
    PortRange const usual{32768, 60999};
    std::istringstream{read_text("/proc/sys/net/ipv4/ip_local_port_range")} >> first >> last;
#endif
    if (first < 1 || first > last || last > 65535)
        return usual;
    return {static_cast<std::uint16_t>(first), static_cast<std::uint16_t>(last)};
}

std::optional<std::uint64_t> raise_open_files() noexcept
{
    rlimit limit{};
    if (::getrlimit(RLIMIT_NOFILE, &limit) != 0)
        return std::nullopt;
    if (limit.rlim_cur < limit.rlim_max)
    {
        auto const before = limit.rlim_cur;
        limit.rlim_cur = limit.rlim_max;
#ifdef __APPLE__
        limit.rlim_cur = std::min<rlim_t>(limit.rlim_max, OPEN_MAX); // more is refused
#endif
        if (::setrlimit(RLIMIT_NOFILE, &limit) != 0)
            limit.rlim_cur = before;
    }
    return static_cast<std::uint64_t>(limit.rlim_cur);
}

Pid own_pid() noexcept
{
    return static_cast<Pid>(::getpid());
}

std::optional<std::uint64_t> memory_use(Pid pid)
{
    if (!valid(pid))
        return std::nullopt;
#ifdef __APPLE__
    rusage_info_v0 info{};
    if (::proc_pid_rusage(native(pid), RUSAGE_INFO_V0, reinterpret_cast<rusage_info_t*>(&info)) != 0) // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
        return std::nullopt;
    return info.ri_phys_footprint; // what the Activity Monitor shows
#else
    auto const folder = "/proc/" + std::to_string(pid);
    auto kib = field(read_text(folder + "/smaps_rollup"), "Pss");
    if (!kib) // not ours to read, or a kernel without it: all that it has in RAM
        kib = field(read_text(folder + "/status"), "VmRSS");
    return kib ? std::optional{*kib * 1024} : std::nullopt;
#endif
}

std::optional<std::uint64_t> process_tag(Pid pid)
{
    if (!valid(pid))
        return std::nullopt;
#ifdef __APPLE__
    proc_bsdinfo info{};
    if (::proc_pidinfo(native(pid), PROC_PIDTBSDINFO, 0, &info, sizeof info) != static_cast<int>(sizeof info) ||
        info.pbi_status == SZOMB)
        return std::nullopt;
    return info.pbi_start_tvsec * 1'000'000 + info.pbi_start_tvusec;
#else
    // "pid (name) state ppid ... start ...": the state is the first field after the name, the start the twentieth. The name may
    // hold spaces and parentheses: cut after the last one.
    auto const text = read_text("/proc/" + std::to_string(pid) + "/stat");
    auto const close = text.rfind(')');
    if (close == std::string::npos)
        return std::nullopt;
    std::istringstream fields{text.substr(close + 1)};
    std::string word;
    for (int i = 0; i < 20 && fields >> word; ++i)
        if (i == 0 && (word == "Z" || word == "X"))
            return std::nullopt; // dead already
    return fields ? to_number(word) : std::nullopt;
#endif
}

ProcessCheck check_process(Pid pid, std::uint64_t tag)
{
    if (!valid(pid))
        return {};
    int status = 0;
    auto const result = ::waitpid(native(pid), &status, WNOHANG);
    if (result == native(pid))
        return {Liveness::exited, WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status)};
    if (result == 0)
        return {Liveness::running, std::nullopt};
    // Not our child: is it still the process we knew?
    auto const now = process_tag(pid);
    if (!now || (tag != 0 && *now != tag))
        return {};
    return {Liveness::running, std::nullopt};
}

void kill_process(Pid pid) noexcept
{
    if (!valid(pid))
        return;
    (void)::kill(-native(pid), SIGKILL); // with what it launched itself, and did not detach
    (void)::kill(native(pid), SIGKILL);
}

bool is_program(std::filesystem::path const& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) && ::access(path.c_str(), X_OK) == 0;
}

} // namespace cm::supervise::platform
