// SPDX-License-Identifier: MIT
// The program the tests of the centre run: the real supervisor (run_centre), which launches this same program as its services.
// The social service and the web page are the common part of any service (run_service); the login service and the store are played here, on ServiceRuntime like any
// service, and misbehave when a file of <data>/fake/ asks for it, <kind> being login or store:
//   <kind>.crash_once    once ready: removes the file, then exits with code 3
//   <kind>.stuck_once    once ready: removes the file; its worker stops petting its watchdog (limit 300 ms)
//   <kind>.slow_stop     on a stop: waits as many milliseconds as the file says before ending (a drain)
//   <kind>.disk_fall     at any moment once ready: removes the file, then exits with code 74 (its disk refused writes too long)
// They append to <data>/fake/events one line per event: "<kind> ready <pid>", "<kind> stop <pid> <grace ms>", "<kind> end <pid>",
// and write their launch block to <data>/fake/<kind>.block.
// Safety net: 20 s without its supervisor, one exits (code 4): nothing outlives a failed test for long.
//
//   cm_centre_program --data <dir> [--logs <dir>]           the supervisor
//   cm_centre_program <kind> --data <dir> --supervised      a service
//   cm_centre_program --interrupt <pid>                     Windows: Ctrl-Break in the console of this process
#include "centre/Run.h"
#include "centre/Service.h"

#include <cm/paths/Paths.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/ServiceRuntime.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using cm::link::ProcessKind;

bool take(fs::path const& file)
{
    std::error_code error;
    return fs::remove(file, error);
}

void event(fs::path const& dir, std::string const& line)
{
    std::ofstream{dir / "events", std::ios::app} << line + "\n";
}

int play(ProcessKind kind, fs::path const& data, bool supervised)
{
    auto const name = std::string{cm::link::to_string(kind)};
    auto const fake = data / "fake";
    std::error_code error;
    fs::create_directories(fake, error);
    auto const pid = std::to_string(cm::supervise::platform::own_pid());

    cm::log::Log log;
    auto const screen = log.add_screen({});
    cm::supervise::ServiceRuntime::Options options;
    options.kind = kind;
    options.data_dir = data;
    options.supervised = supervised;
    options.software = "fake " + name;
    options.log = &log;
    options.outputs = {screen};
    options.watch_period = 50ms;
    options.link.first_delay = 50ms;
    options.link.max_delay = 250ms;
    auto runtime = cm::supervise::ServiceRuntime::open(std::move(options));
    if (!runtime)
    {
        log.error("{}", runtime.error());
        return 1;
    }
    auto& rt = **runtime;
    if (rt.launch_info())
        if (auto const text = rt.launch_info()->to_string())
            std::ofstream{fake / (name + ".block"), std::ios::binary} << *text;

    std::atomic<bool> working{true};
    std::atomic<bool> stall{false};
    std::thread worker{[&, watch = rt.watchdog().watch("worker", 300ms)]() mutable {
        while (working.load())
        {
            if (!stall.load())
                watch.pet();
            std::this_thread::sleep_for(20ms);
        }
    }};
    // The safety net, and the misbehaviours, on a thread of their own: wait() blocks this one.
    std::thread behaviour{[&] {
        std::this_thread::sleep_for(100ms);
        rt.ready();
        event(fake, name + " ready " + pid);
        std::this_thread::sleep_for(150ms); // the ready state reaches the supervisor first
        if (take(fake / (name + ".crash_once")))
            std::_Exit(3);
        if (take(fake / (name + ".stuck_once")))
        {
            event(fake, name + " stuck " + pid);
            stall = true;
        }
        auto last = std::chrono::steady_clock::now();
        while (!rt.stop_requested())
        {
            if (take(fake / (name + ".disk_fall")))
                std::_Exit(cm::supervise::exit_code::disk_refused);
            if (rt.connected())
                last = std::chrono::steady_clock::now();
            else if (std::chrono::steady_clock::now() - last > 20s)
            {
                event(fake, name + " orphan " + pid);
                std::_Exit(4);
            }
            std::this_thread::sleep_for(50ms);
        }
    }};

    auto const stop = rt.wait();
    event(fake, name + " stop " + pid + " " + std::to_string(stop.grace.count()));
    std::ifstream slow{fake / (name + ".slow_stop")};
    if (int ms = 0; slow >> ms)
        std::this_thread::sleep_for(std::chrono::milliseconds{ms});
    working = false;
    worker.join();
    behaviour.join();
    event(fake, name + " end " + pid);
    return 0;
}

int interrupt([[maybe_unused]] char const* pid)
{
#ifdef _WIN32
    ::FreeConsole();
    if (!::AttachConsole(static_cast<DWORD>(std::strtoul(pid, nullptr, 10))))
        return 1;
    ::SetConsoleCtrlHandler([](DWORD) -> BOOL { return TRUE; }, TRUE); // not us
    return ::GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, 0) ? 0 : 1;
#else
    return 1;
#endif
}

} // namespace

int main(int argc, char** argv)
{
    fs::path data;
    fs::path logs;
    std::string_view role;
    bool supervised = false;
    for (int i = 1; i < argc; ++i)
    {
        std::string_view const arg{argv[i]};
        if (arg == "--interrupt" && i + 1 < argc)
            return interrupt(argv[++i]);
        if (arg == "--data" && i + 1 < argc)
            data = cm::paths::from_utf8(argv[++i]);
        else if (arg == "--logs" && i + 1 < argc)
            logs = cm::paths::from_utf8(argv[++i]);
        else if (arg == "--supervised")
            supervised = true;
        else
            role = arg;
    }
    if (role == "login")
        return play(ProcessKind::login, data, supervised);
    if (role == "store")
        return play(ProcessKind::store, data, supervised);
    for (auto const kind : {ProcessKind::social, ProcessKind::web, ProcessKind::relay, ProcessKind::map})
        if (role == cm::link::to_string(kind))
            return cm::centre::run_service({kind, data, supervised});
    return cm::centre::run_centre({data, cm::paths::executable(), logs});
}
