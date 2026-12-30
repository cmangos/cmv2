// SPDX-License-Identifier: MIT
// A supervisor in a process of its own, for the test that kills it with SIGKILL (as the supervisor would be killed):
//
//     cm_supervise_test_supervisor <dir> <child binary> [--start]
//
// Records in <dir>/supervisor.db, its key in <dir>/supervisor.key (kept: its children pin it), one line per status in
// <dir>/statuses ("<id> <state> <pid>"). With --start, it allows the profile "store" (the child binary, data directory
// <dir>/data) and starts child 2 from it (restarted on failure). When <dir>/leave is there: detaches (the children
// keep running), exits.
#include <cm/link/Keys.h>
#include <cm/store/Database.h>
#include <cm/store/Tables.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/DatabaseRecords.h>
#include <cm/supervise/Supervisor.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

namespace
{

namespace fs = std::filesystem;
using namespace std::chrono_literals;

int fail(std::string_view why)
{
    std::cerr << "test supervisor: " << why << "\n";
    return 2;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
        return fail("usage: <dir> <child binary> [--start]");
    fs::path const dir = argv[1];
    fs::path const child = argv[2];
    bool const start = argc > 3 && std::string_view{argv[3]} == "--start";

    auto db = cm::store::Database::open(dir / "supervisor.db");
    if (!db)
        return fail(db.error().message);
    if (!db->table_exists("supervise_child").value_or(true) &&
        !db->execute_script(cm::store::create_sql(db->engine(), {.tables = cm::supervise::supervise_tables(), .indexes = {}})))
        return fail("tables");
    cm::supervise::DatabaseChildStore records{*db};

    auto const key_file = dir / "supervisor.key";
    std::optional<cm::link::KeyPair> key;
    if (fs::exists(key_file))
    {
        std::ifstream in{key_file};
        auto loaded = cm::link::KeyPair::from_pem(std::string{std::istreambuf_iterator<char>{in}, {}});
        if (!loaded)
            return fail("key");
        key = std::move(*loaded);
    }
    else
    {
        auto made = cm::link::KeyPair::generate();
        if (!made || !made->private_pem())
            return fail("key");
        std::ofstream{key_file} << *made->private_pem(); // a test: no secret
        key = std::move(*made);
    }

    if (start)
    {
        fs::create_directories(dir / "data");
        auto const profile = cm::supervise::make_profile("store", cm::link::ProcessKind::store, child, dir / "data");
        if (!profile || !records.put_profile(*profile))
            return fail("profile");
    }

    boost::asio::io_context io;
    cm::supervise::SupervisorOptions options;
    options.settings.heartbeat = 50ms;
    options.settings.freeze_timeout = 2'000ms;
    options.settings.stop_grace = 500ms;
    options.settings.restart_delay_min = 50ms;
    options.settings.restart_delay_max = 200ms;
    options.tick = 20ms;
    // Not the machine's: one that gives nearly all its ports to the system leaves the same few to every test that runs at that time.
    options.ephemeral_ports = cm::supervise::platform::PortRange{32768, 60999};
    options.role = cm::link::PeerRole::supervisor;
    options.name = "test supervisor";
    options.software = "cm_supervise test supervisor";
    options.directory.login = {"127.0.0.1", 3725};
    options.directory.store = {"127.0.0.1", 3726};
    options.directory.social = {"127.0.0.1", 3727};
    options.directory.centre_key = key->fingerprint();
    std::ofstream statuses{dir / "statuses", std::ios::app};
    auto supervisor = cm::supervise::Supervisor::create(
        io.get_executor(), records, std::move(*key), options, [&](const cm::link::msg::ProcessStatus& status) {
            statuses << status.process_id << " " << static_cast<int>(status.state) << " " << status.pid << std::endl;
        });
    if (auto started = supervisor->start(); !started)
        return fail(started.error());
    if (start)
        if (auto child_started = supervisor->start_child({2, "store", 0, cm::supervise::Restart::on_failure});
            !child_started)
            return fail(child_started.error().detail);

    // Its end, asked for by a file: the same on every system.
    boost::asio::steady_timer timer{io};
    std::function<void()> watch = [&] {
        timer.expires_after(20ms);
        timer.async_wait([&](const boost::system::error_code&) {
            if (!fs::exists(dir / "leave"))
                return watch();
            supervisor->detach();
            timer.expires_after(200ms);
            timer.async_wait([&](const boost::system::error_code&) { io.stop(); });
        });
    };
    watch();
    io.run();
    return 0;
}
