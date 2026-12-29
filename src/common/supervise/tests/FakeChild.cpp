// SPDX-License-Identifier: MIT
// The tests' stand-in for a supervised process. Started as `<binary> --data <dir> --node` (or --supervised), with its
// launch block on stdin. It enrols with its supervisor (SupervisedLink), reports `loading` then `ready`, and beats
// until it is told to stop.
//
// Behaviour, from files in its data directory (the tests create them):
//   crash_once    once ready: removes the file, then exits with code 3
//   crash_always  once ready: exits with code 3
//   refuse_once   once connected: removes the file, says why it cannot start (not_ready), then exits with code 1
//   freeze_once   once ready: removes the file, then blocks its only thread (no heartbeat) for 20 s, exits with 5
//   stuck_once    once ready: removes the file; its worker thread stops petting its watchdog (limit 200 ms): the
//                 link reports it stuck; the process itself still answers (a clean stop works)
//   slow_return   a lost link is made again after a few seconds (4 s at most), as a real service that found nobody for a while
//   ignore_stop   ProcessStop is acknowledged, then ignored
//   grow_mb       300 ms after it is ready: allocates and touches as many megabytes as the file says
// It appends its pid to `pids`, writes its key fingerprint to `key.<pid>`, its launch block to `block.<pid>` and the
// flag it was started with to `flag.<pid>`.
// Safety net: 8 s without a link to its supervisor, it exits (code 4): nothing outlives a failed test for long.
#include <cm/link/Tls.h>
#include <cm/supervise/LaunchInfo.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/SupervisedLink.h>
#include <cm/supervise/Watchdog.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

namespace asio = boost::asio;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using cm::link::ProcessState;

constexpr auto orphan_timeout = 8s;

bool take(const fs::path& file)
{
    std::error_code error;
    return fs::remove(file, error);
}

bool has(const fs::path& file)
{
    std::error_code error;
    return fs::exists(file, error);
}

} // namespace

int main(int argc, char** argv)
{
    fs::path data;
    std::string flag;
    for (int i = 1; i < argc; ++i)
    {
        std::string_view const arg{argv[i]};
        if (arg == "--data" && i + 1 < argc)
            data = argv[++i];
        else if (arg == "--node" || arg == "--supervised")
            flag = arg;
    }
    if (data.empty() || flag.empty())
    {
        std::cerr << "fake child: expected --data <dir> --node|--supervised\n";
        return 2;
    }

    std::string input;
    char buffer[1024];
    while (auto const n = std::fread(buffer, 1, sizeof buffer, stdin))
    {
        input.append(buffer, n);
        if (input.size() > cm::supervise::max_launch_block)
            break;
    }
    auto info = cm::supervise::LaunchInfo::parse(input);
    if (!info)
    {
        std::cerr << "fake child: bad launch block: " << info.error() << "\n";
        return 2;
    }
    auto const pid = cm::supervise::platform::own_pid();
    auto const tag = "[fake child " + std::to_string(info->process_id) + " pid " + std::to_string(pid) + "] ";
    std::ofstream{data / "pids", std::ios::app} << pid << "\n";
    std::ofstream{data / ("block." + std::to_string(pid))} << input;
    std::ofstream{data / ("flag." + std::to_string(pid))} << flag;

    auto key = cm::link::KeyPair::generate();
    if (!key)
        return 2;
    std::ofstream{data / ("key." + std::to_string(pid))} << key->fingerprint().to_string();
    auto tls = cm::link::make_tls_context(*key);
    if (!tls)
        return 2;

    asio::io_context io;
    cm::supervise::SupervisedLink::Options options;
    options.first_delay = 50ms;
    options.max_delay = 250ms;
    if (has(data / "slow_return"))
        options.first_delay = options.max_delay = 4s;
    options.software = "fake child";
    options.timing.missed_heartbeats = 10;
    // An attempt to a port another program holds (a supervisor that moved) gives up well before orphan_timeout.
    options.timing.handshake_timeout = 3s;
    auto created = cm::supervise::SupervisedLink::create(io.get_executor(), *info, *tls, options);
    if (!created)
    {
        std::cerr << tag << created.error() << "\n";
        return 2;
    }
    auto link = *created;

    // A worker thread under the watchdog.
    auto watchdog = std::make_shared<cm::supervise::Watchdog>();
    std::atomic<bool> working{true};
    std::atomic<bool> stall{false};
    std::thread worker{[&, watch = watchdog->watch("worker", 200ms)]() mutable {
        while (working.load())
        {
            if (!stall.load())
                watch.pet();
            std::this_thread::sleep_for(20ms);
        }
    }};

    asio::steady_timer ready{io};
    asio::steady_timer behaviour{io};
    asio::steady_timer grow{io};
    asio::steady_timer orphan{io};
    auto last_link = std::chrono::steady_clock::now();
    bool stopping = false;
    std::vector<char> ballast;

    link->on_connection([&](bool connected) {
        std::cerr << tag << (connected ? "connected to its supervisor\n" : "lost its supervisor\n");
        last_link = std::chrono::steady_clock::now();
    });
    link->on_stop([&](cm::link::StopMode mode, std::chrono::milliseconds grace) {
        if (has(data / "ignore_stop"))
        {
            std::cerr << tag << "stop ignored\n";
            return;
        }
        std::cerr << tag << "stopping (" << cm::link::to_string(mode) << ", grace " << grace.count() << " ms)\n";
        stopping = true;
        ready.cancel();
        behaviour.cancel();
        grow.cancel();
        orphan.cancel();
        link->set_state(ProcessState::stopping, cm::link::NotReadyCause::none, "stopping");
        link->close();
    });

    std::function<void()> become_ready = [&] {
        if (!link->connected())
        {
            ready.expires_after(20ms);
            ready.async_wait([&](const boost::system::error_code& error) {
                if (!error)
                    become_ready();
            });
            return;
        }
        if (take(data / "refuse_once"))
        {
            link->set_state(ProcessState::not_ready, cm::link::NotReadyCause::none, "a setting is wrong");
            behaviour.expires_after(150ms); // it reaches the supervisor first
            behaviour.async_wait([](const boost::system::error_code&) { std::_Exit(1); });
            return;
        }
        link->set_state(ProcessState::ready, cm::link::NotReadyCause::none, "ready");
        if (has(data / "grow_mb"))
        {
            grow.expires_after(300ms); // later than the ready state: only the supervisor's samples can see it
            grow.async_wait([&](const boost::system::error_code& error) {
                if (error)
                    return;
                std::size_t megabytes = 0;
                std::ifstream{data / "grow_mb"} >> megabytes;
                ballast.assign(megabytes << 20U, 1); // resident: every page is written
                std::cerr << tag << "grew by " << megabytes << " MB\n";
            });
        }
        if (take(data / "stuck_once"))
        {
            std::cerr << tag << "the worker stops\n";
            stall = true;
            return;
        }
        bool const crash = take(data / "crash_once") || has(data / "crash_always");
        bool const freeze = !crash && take(data / "freeze_once");
        if (!crash && !freeze)
            return;
        behaviour.expires_after(150ms); // the ready state reaches the supervisor first
        behaviour.async_wait([&, crash](const boost::system::error_code& error) {
            if (error)
                return;
            if (crash)
            {
                std::cerr << tag << "crashing\n";
                std::_Exit(3);
            }
            std::cerr << tag << "freezing\n";
            std::this_thread::sleep_for(20s);
            std::_Exit(5);
        });
    };

    std::function<void()> watch_orphan = [&] {
        orphan.expires_after(100ms);
        orphan.async_wait([&](const boost::system::error_code& error) {
            if (error || stopping)
                return;
            auto const now = std::chrono::steady_clock::now();
            if (link->connected())
                last_link = now;
            else if (now - last_link > orphan_timeout)
            {
                std::cerr << tag << "no supervisor for too long, exiting\n";
                std::_Exit(4);
            }
            watch_orphan();
        });
    };

    link->start();
    link->watch(watchdog, 50ms);
    link->set_state(ProcessState::loading, cm::link::NotReadyCause::none, "loading");
    ready.expires_after(100ms);
    ready.async_wait([&](const boost::system::error_code& error) {
        if (!error)
            become_ready();
    });
    watch_orphan();
    io.run();
    working = false;
    worker.join();
    std::cerr << tag << "stopped\n";
    return 0;
}
