// SPDX-License-Identifier: MIT
// The supervisor end to end, in this process: real child processes (tests/FakeChild.cpp) under both policies, the
// node's (never restarted: reported) and the supervisor's (restarted, then given up).
#include <boost/test/unit_test.hpp>

#include <cm/store/Database.h>
#include <cm/paths/Paths.h>
#include <cm/store/Tables.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/PortFile.h>
#include <cm/supervise/DatabaseRecords.h>
#include <cm/supervise/Process.h>
#include <cm/supervise/Supervisor.h>
#include <cm/test/TempDir.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace cm::supervise;
using namespace std::chrono_literals;
namespace asio = boost::asio;
namespace fs = std::filesystem;
using namespace cm; // link:: is cm::link (an alias would clash with POSIX link())
using link::ProcessKind;
using link::ProcessState;
using link::msg::ProcessStatus;

namespace
{

bool contains(std::string_view text, std::string_view part)
{
    return text.find(part) != std::string_view::npos;
}

void touch(const fs::path& file)
{
    std::ofstream{file} << "1";
}

auto state_is(ProcessState state)
{
    return [state](const ProcessStatus& status) { return status.state == state; };
}

std::filesystem::path program(std::string_view name)
{
    auto path = cm::paths::executable_dir() / name;
    path += cm::paths::executable().extension();
    return path;
}

// Whether the process still runs. Its supervisor alone is told how it ended.
bool alive(std::uint32_t pid)
{
#ifndef _WIN32
    // One of ours: until its end is complete. Linux shows a process of several threads as dead while the last ones still end.
    siginfo_t info{};
    if (::waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) == 0)
        return static_cast<std::uint32_t>(info.si_pid) != pid;
#endif
    return platform::process_tag(pid).has_value();
}

// Kills a fake child still running, and waits for its end.
void kill_child(std::uint32_t pid)
{
    platform::kill_process(pid);
    while (platform::check_process(pid, 0).liveness == platform::Liveness::running)
        std::this_thread::sleep_for(5ms);
}

// A store whose disk takes its time: what is kept is said when the test says so.
class SlowStore final : public ChildStore
{
public:
    explicit SlowStore(ChildStore& in) : m_in(in) {}
    StoreResult<std::vector<Profile>> profiles() override { return m_in.profiles(); }
    StoreResult<std::optional<Profile>> profile(std::string_view name) override { return m_in.profile(name); }
    StoreResult<void> put_profile(const Profile& profile) override { return m_in.put_profile(profile); }
    StoreResult<bool> remove_profile(std::string_view name) override { return m_in.remove_profile(name); }
    StoreResult<std::vector<ChildRecord>> children() override { return m_in.children(); }
    StoreResult<void> put_child(const ChildRecord& child) override { return m_in.put_child(child); }
    StoreResult<void> put_child_then(const ChildRecord& child, std::function<void()> kept) override
    {
        waiting.push_back(std::move(kept));
        return m_in.put_child(child);
    }
    StoreResult<void> remove_child(std::uint64_t id) override { return m_in.remove_child(id); }
    StoreResult<std::optional<std::uint16_t>> listen_port() override { return m_in.listen_port(); }
    StoreResult<void> set_listen_port(std::uint16_t port) override { return m_in.set_listen_port(port); }
    void take()
    {
        for (auto const& kept : std::exchange(waiting, {}))
            kept();
    }

    std::vector<std::function<void()>> waiting;

private:
    ChildStore& m_in;
};

class World
{
public:
    World()
    {
        auto key = link::KeyPair::generate();
        BOOST_REQUIRE(key.has_value());
        m_key = std::move(*key);
        settings.heartbeat = 50ms;
        settings.connect_timeout = 15s;
        settings.freeze_timeout = 1'000ms;
        settings.stop_grace = 500ms;
        settings.restart_delay_min = 50ms;
        settings.restart_delay_max = 200ms;
        settings.restart_max_failures = 5;
        settings.restart_window = 60s;
        settings.memory_sample = 100ms;
        directory.login = {"192.168.1.10", 3725};
        directory.store = {"192.168.1.10", 3726};
        directory.social = {"2001:db8::1", 3727};
        directory.centre_key = m_key.fingerprint();
    }

    ~World()
    {
        if (supervisor)
            supervisor->detach();
        for (auto const& dir : dirs)
            for (auto const pid : pids(dir))
                kill_child(pid);
        run_for(100ms);
        supervisor.reset();
        dirs.clear(); // removed once the children and the supervisor are gone
    }

    World(const World&) = delete;
    World& operator=(const World&) = delete;

    template <class Predicate>
    bool run_until(Predicate predicate, std::chrono::milliseconds limit = 20s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (!predicate())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            if (io.stopped())
                io.restart();
            io.run_one_for(10ms);
        }
        return true;
    }

    void run_for(std::chrono::milliseconds duration)
    {
        auto const end = std::chrono::steady_clock::now() + duration;
        run_until([&] { return std::chrono::steady_clock::now() >= end; }, duration + 1s);
    }

    fs::path data_dir()
    {
        return dirs.emplace_back("cm_supervise_test").path();
    }

    void allow(const std::string& name, ProcessKind kind, const fs::path& dir,
               const fs::path& binary = program("cm_supervise_fake_child"))
    {
        auto const expansion = link::is_game_kind(kind) ? std::optional{link::Expansion::tbc} : std::nullopt;
        auto const profile = make_profile(name, kind, binary, dir, expansion);
        BOOST_REQUIRE_MESSAGE(profile.has_value(), (profile.has_value() ? "" : profile.error()));
        BOOST_REQUIRE(records().put_profile(*profile).has_value());
    }

    // From now on, the records are in a SQLite database in `dir`; reopen_sqlite() opens it again, as a restarted
    // program would.
    void use_sqlite(const fs::path& dir)
    {
        m_sqlite_path = dir / "supervise.db";
        reopen_sqlite();
    }

    void reopen_sqlite()
    {
        sqlite.reset();
        db.reset();
        auto opened = cm::store::Database::open(m_sqlite_path);
        BOOST_REQUIRE(opened.has_value());
        db = std::make_unique<cm::store::Database>(std::move(*opened));
        if (!db->table_exists("supervise_child").value_or(true))
            BOOST_REQUIRE(db->execute_script(cm::store::create_sql(db->engine(), {.tables = supervise_tables(), .indexes = {}})).has_value());
        sqlite = std::make_unique<DatabaseChildStore>(*db);
    }

    ChildStore& records() { return sqlite ? static_cast<ChildStore&>(*sqlite) : memory; }

    void start_supervisor(link::PeerRole role = link::PeerRole::node)
    {
        SupervisorOptions options;
        options.settings = settings;
        options.tick = 20ms;
        options.role = role;
        options.name = "test supervisor";
        options.software = "cm_supervise test";
        options.directory = directory;
        options.prepare_launch = prepare_launch;
        options.port_file = port_file;
        options.ephemeral_ports = ports;
        supervisor = Supervisor::create(io.get_executor(), slow ? static_cast<ChildStore&>(*slow) : records(), m_key, options,
                                        [this](const ProcessStatus& status) { statuses.push_back(status); });
        auto const started = supervisor->start();
        BOOST_REQUIRE_MESSAGE(started.has_value(), (started.has_value() ? "" : started.error()));
    }

    // The supervisor goes (its children stay), as a program that exits.
    void stop_supervisor()
    {
        BOOST_REQUIRE(supervisor);
        supervisor->detach();
        run_for(200ms); // the links finish closing
        supervisor.reset();
    }

    cm::expected<std::uint32_t, OrderError> start(std::uint64_t id, const std::string& profile, std::uint32_t realm,
                                                  Restart restart = Restart::never)
    {
        return supervisor->start_child({id, profile, realm, restart});
    }

    std::optional<ProcessStatus> wait_status(std::uint64_t id, std::size_t from,
                                             const std::function<bool(const ProcessStatus&)>& predicate,
                                             std::chrono::milliseconds limit = 20s)
    {
        std::optional<ProcessStatus> found;
        run_until(
            [&] {
                for (auto i = from; i < statuses.size(); ++i)
                    if (statuses[i].process_id == id && predicate(statuses[i]))
                    {
                        found = statuses[i];
                        return true;
                    }
                return false;
            },
            limit);
        return found;
    }

    [[nodiscard]] std::size_t mark() const { return statuses.size(); }

    static std::vector<std::uint32_t> pids(const fs::path& dir)
    {
        std::vector<std::uint32_t> all;
        std::ifstream file{dir / "pids"};
        std::uint32_t pid = 0;
        while (file >> pid)
            all.push_back(pid);
        return all;
    }

    static std::string read(const fs::path& file)
    {
        std::ifstream in{file};
        return std::string{std::istreambuf_iterator<char>{in}, {}};
    }

    asio::io_context io;
    Settings settings;
    Directory directory;
    std::function<cm::expected<void, std::string>(const ChildRecord&, LaunchInfo&)> prepare_launch;
    fs::path port_file; // SupervisorOptions::port_file
    platform::PortRange ports{32768, 60999}; // SupervisorOptions::ephemeral_ports: the same on every machine
    MemoryChildStore memory;
    std::unique_ptr<cm::store::Database> db;
    std::unique_ptr<DatabaseChildStore> sqlite;
    std::unique_ptr<SlowStore> slow; // over the records
    std::shared_ptr<Supervisor> supervisor;
    std::vector<ProcessStatus> statuses;
    std::vector<cm::test::TempDir> dirs;

private:
    link::KeyPair m_key;
    fs::path m_sqlite_path;
};

} // namespace

BOOST_AUTO_TEST_SUITE(node_policy)

// A node: the process runs, reports its key, stops by message; the order is idempotent.
BOOST_FIXTURE_TEST_CASE(a_started_process_runs_reports_its_key_and_stops_by_message, World)
{
    auto const dir = data_dir();
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const from = mark();
    auto const started = start(7, "tbc", 2);
    BOOST_REQUIRE_MESSAGE(started.has_value(), (started.has_value() ? "" : started.error().detail));
    auto const pid = *started;
    BOOST_TEST(pid > 0);
    BOOST_TEST(wait_status(7, from, state_is(ProcessState::launching)).has_value());
    auto const ready = wait_status(7, from, state_is(ProcessState::ready));
    BOOST_REQUIRE(ready.has_value());
    BOOST_TEST(ready->pid == *started);
    BOOST_TEST(ready->memory_mb > 0u);
    BOOST_REQUIRE(ready->keys.size() == 1u);
    BOOST_TEST((ready->keys.front().kind == ProcessKind::map));
    BOOST_TEST(link::Fingerprint{ready->keys.front().key}.to_string() == read(dir / ("key." + std::to_string(pid))));

    // The launch block: its identity on the supervisor's link, the directory, the realm.
    auto const block = LaunchInfo::parse(read(dir / ("block." + std::to_string(pid))));
    BOOST_REQUIRE(block.has_value());
    BOOST_TEST(block->process_id == 7u);
    BOOST_TEST(block->realm == 2u);
    BOOST_TEST(block->profile == "tbc");
    BOOST_REQUIRE(block->identities.size() == 1u);
    BOOST_TEST(block->identities.front().invitation.port == supervisor->port());
    BOOST_TEST((block->identities.front().invitation.server_key == supervisor->fingerprint()));
    BOOST_TEST((block->social == directory.social));
    BOOST_TEST((block->centre_key == directory.centre_key));
    BOOST_TEST(read(dir / ("flag." + std::to_string(pid))) == "--node");

    // Kept in the records, for re-adoption; in NodeHello's list.
    auto const kept = records().children();
    BOOST_REQUIRE(kept->size() == 1u);
    BOOST_TEST(kept->front().pid == *started);
    BOOST_TEST(kept->front().process_tag != 0u);
    BOOST_TEST((kept->front().restart == Restart::never));
    BOOST_REQUIRE(supervisor->running().size() == 1u);
    BOOST_TEST(supervisor->running().front().realm == 2u);

    // The same order again (after a reconnection of the login service, say) is answered with the same process.
    auto const again = start(7, "tbc", 2);
    BOOST_REQUIRE(again.has_value());
    BOOST_TEST(*again == *started);
    auto const conflict = start(7, "tbc", 3);
    BOOST_REQUIRE(!conflict.has_value());
    BOOST_TEST((conflict.error().code == link::ProcessOrderCode::conflict));
    BOOST_TEST((acknowledge(5, conflict).result == link::CommandResult::refused));
    BOOST_TEST(acknowledge(5, again).value == *started);

    auto const before_stop = mark();
    BOOST_REQUIRE(supervisor->stop_child(7, link::StopMode::graceful, 5s).has_value());
    auto const stopped = wait_status(7, before_stop, state_is(ProcessState::stopped));
    BOOST_REQUIRE(stopped.has_value());
    BOOST_TEST(stopped->exit_code == 0); // it stopped by itself, on the message
    BOOST_TEST(stopped->keys.empty());
    BOOST_TEST(!alive(pid));
    BOOST_TEST(records().children()->empty());
    BOOST_TEST(pids(dir).size() == 1u);
    auto const unknown = supervisor->stop_child(7, link::StopMode::graceful);
    BOOST_REQUIRE(!unknown.has_value());
    BOOST_TEST((unknown.error().result == link::CommandResult::stale));
}

BOOST_FIXTURE_TEST_CASE(a_crash_is_reported_and_never_restarted_by_a_node, World)
{
    auto const dir = data_dir();
    touch(dir / "crash_once");
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const from = mark();
    BOOST_REQUIRE(start(7, "tbc", 2).has_value());
    auto const crashed = wait_status(7, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(crashed->exit_code == 3);
    BOOST_TEST(crashed->pid == 0u);
    BOOST_TEST(!contains(crashed->detail, "restart"));
    run_for(500ms);
    BOOST_TEST(pids(dir).size() == 1u); // a confirmed death: the login service decides
    BOOST_TEST(records().children()->empty());
    BOOST_TEST(supervisor->statuses().empty());
}

BOOST_FIXTURE_TEST_CASE(a_frozen_process_is_killed_and_reported, World)
{
    auto const dir = data_dir();
    touch(dir / "freeze_once");
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const from = mark();
    auto const started = start(7, "tbc", 2);
    BOOST_REQUIRE(started.has_value());
    auto const frozen = wait_status(7, from, [](const ProcessStatus& status) {
        return status.state == ProcessState::stopping && contains(status.detail, "frozen");
    });
    BOOST_REQUIRE(frozen.has_value());
    auto const crashed = wait_status(7, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(crashed->exit_code == -9);
    BOOST_TEST(contains(crashed->detail, "frozen"));
    BOOST_TEST(contains(crashed->detail, "killed by its supervisor"));
    run_for(300ms);
    BOOST_TEST(pids(dir).size() == 1u);
    BOOST_TEST(!alive(*started));
}

BOOST_FIXTURE_TEST_CASE(a_process_that_never_connects_is_frozen, World)
{
    settings.connect_timeout = 500ms;
    auto const dir = data_dir();
    allow("tbc", ProcessKind::map, dir, program("cm_supervise_child")); // runs, never connects
    start_supervisor();
    auto const from = mark();
    auto const started = start(7, "tbc", 2);
    BOOST_REQUIRE(started.has_value());
    auto const frozen = wait_status(7, from, [](const ProcessStatus& status) {
        return status.state == ProcessState::stopping && contains(status.detail, "not connected");
    });
    BOOST_REQUIRE(frozen.has_value());
    auto const crashed = wait_status(7, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(crashed->exit_code == -9);
    BOOST_TEST(!alive(*started));
}

BOOST_FIXTURE_TEST_CASE(kinds_a_node_does_not_start, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const centre = start(1, "store", 0);
    BOOST_REQUIRE(!centre.has_value());
    BOOST_TEST((centre.error().code == link::ProcessOrderCode::not_allowed));
    auto const missing = start(1, "nope", 2);
    BOOST_REQUIRE(!missing.has_value());
    BOOST_TEST((missing.error().code == link::ProcessOrderCode::not_allowed));
    auto const no_realm = start(1, "tbc", 0);
    BOOST_REQUIRE(!no_realm.has_value());
    BOOST_TEST(records().children()->empty());
}

BOOST_FIXTURE_TEST_CASE(stop_mode_kill_kills_at_once, World)
{
    auto const dir = data_dir();
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const from = mark();
    BOOST_REQUIRE(start(7, "tbc", 2).has_value());
    BOOST_REQUIRE(wait_status(7, from, state_is(ProcessState::ready)));
    auto const before_stop = mark();
    BOOST_REQUIRE(supervisor->stop_child(7, link::StopMode::kill).has_value());
    auto const stopped = wait_status(7, before_stop, state_is(ProcessState::stopped), 2s);
    BOOST_REQUIRE(stopped.has_value());
    BOOST_TEST(stopped->exit_code == -9);
}

BOOST_FIXTURE_TEST_CASE(a_process_that_ignores_its_stop_is_killed_and_not_restarted, World)
{
    auto const dir = data_dir();
    touch(dir / "ignore_stop");
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::ready)));
    auto const before_stop = mark();
    BOOST_REQUIRE(supervisor->stop_child(2, link::StopMode::graceful, 300ms).has_value());
    auto const stopped = wait_status(2, before_stop, state_is(ProcessState::stopped));
    BOOST_REQUIRE(stopped.has_value());
    BOOST_TEST(stopped->exit_code == -9);
    BOOST_TEST(contains(stopped->detail, "killed by its supervisor"));
    run_for(300ms);
    BOOST_TEST(pids(dir).size() == 1u); // an ordered stop is never followed by a restart
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(centre_policy)

BOOST_FIXTURE_TEST_CASE(a_crashed_service_is_restarted, World)
{
    auto const dir = data_dir();
    touch(dir / "crash_once");
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    auto const crashed = wait_status(2, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(crashed->exit_code == 3);
    BOOST_TEST(contains(crashed->detail, "restart in"));
    auto const back = wait_status(2, from, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid != *started;
    });
    BOOST_REQUIRE(back.has_value());
    BOOST_REQUIRE(back->keys.size() == 1u);
    BOOST_TEST((back->keys.front().kind == ProcessKind::store));
    BOOST_TEST(pids(dir).size() == 2u);
    // The centre's block: no realm, its identity a store.
    auto const block = LaunchInfo::parse(read(dir / ("block." + std::to_string(back->pid))));
    BOOST_REQUIRE(block.has_value());
    BOOST_TEST(block->realm == 0u);
    BOOST_TEST((block->identities.front().kind == ProcessKind::store));
}

BOOST_FIXTURE_TEST_CASE(a_service_that_keeps_failing_is_given_up, World)
{
    settings.restart_max_failures = 3;
    auto const dir = data_dir();
    touch(dir / "crash_always");
    allow("login", ProcessKind::login, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(1, "login", 0, Restart::on_failure).has_value());
    auto const gave_up = wait_status(1, from, [](const ProcessStatus& status) {
        return status.state == ProcessState::crashed && contains(status.detail, "gave up");
    });
    BOOST_REQUIRE(gave_up.has_value());
    BOOST_TEST(contains(gave_up->detail, "3 failures"));
    BOOST_TEST(records().children()->empty());
    run_for(500ms); // nothing more is launched
    auto const all = pids(dir);
    BOOST_TEST(all.size() == 3u);
    for (auto const pid : all)
        BOOST_TEST(!alive(pid));
}

BOOST_FIXTURE_TEST_CASE(a_frozen_service_is_killed_and_restarted, World)
{
    auto const dir = data_dir();
    touch(dir / "freeze_once");
    allow("social", ProcessKind::social, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(3, "social", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    auto const crashed = wait_status(3, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(crashed->exit_code == -9);
    BOOST_TEST(contains(crashed->detail, "frozen"));
    auto const back = wait_status(3, from, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid != *started;
    });
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST(!alive(*started));
}

// Its thread held (a disk that blocks, a machine that slept), the supervisor heard nobody: its delay is not the silence of its
// services, nor their time to come back.
BOOST_FIXTURE_TEST_CASE(what_the_supervisor_did_not_hear_is_not_a_silence, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(1, "store", 0, Restart::on_failure).has_value());
    auto const ready = wait_status(1, from, state_is(ProcessState::ready));
    BOOST_REQUIRE(ready.has_value());
    auto const held = mark();
    std::this_thread::sleep_for(2'500ms); // more than twice the silence that is a freeze
    run_for(500ms);
    for (int i = 0; i < 3; ++i)
    {
        std::this_thread::sleep_for(900ms); // the service gives the link up, and comes back as soon as it is answered
        auto const from_here = mark();
        BOOST_TEST(wait_status(1, from_here, [](const ProcessStatus& status) { return contains(status.detail, "lost its link"); }).has_value());
        std::this_thread::sleep_for(1'500ms); // held again just then: longer than it has to come back
        run_for(500ms);
    }
    run_for(1'500ms);
    std::string told;
    for (auto i = held; i < statuses.size(); ++i)
        told += std::string{link::to_string(statuses[i].state)} + " (" + statuses[i].detail + "); ";
    BOOST_TEST(supervisor->status(1)->pid == ready->pid, told);
    BOOST_TEST((supervisor->status(1)->state == ProcessState::ready), told);
    BOOST_TEST(!contains(told, "frozen"), told);
}

// It was held long enough for a service to give up and pause before it tries again: the pause may be longer than a freeze.
BOOST_FIXTURE_TEST_CASE(a_service_that_pauses_after_the_supervisor_was_held_is_waited_for, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    touch(dir / "slow_return");
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(1, "store", 0, Restart::on_failure).has_value());
    auto const ready = wait_status(1, from, state_is(ProcessState::ready));
    BOOST_REQUIRE(ready.has_value());
    auto const held = mark();
    std::this_thread::sleep_for(800ms);
    BOOST_TEST(wait_status(1, held, [](const ProcessStatus& status) { return contains(status.detail, "lost its link"); }).has_value());
    auto const lost = mark();
    auto const next = wait_status(1, lost, [](const ProcessStatus&) { return true; });
    BOOST_REQUIRE(next.has_value());
    BOOST_TEST((next->state == ProcessState::ready), next->detail);
    BOOST_TEST(next->pid == ready->pid);
}

// Killed at any moment, a supervisor leaves nothing that the next one does not know of: a process begins once it is written that it
// runs, and is said to be ready once its key is.
BOOST_FIXTURE_TEST_CASE(a_process_begins_once_it_is_recorded, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    slow = std::make_unique<SlowStore>(records());
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const pid = start(1, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(pid.has_value());
    run_for(500ms);
    BOOST_TEST(alive(*pid));
    BOOST_TEST(pids(dir).empty()); // it has not begun
    BOOST_TEST_REQUIRE(slow->waiting.size() == 1u);
    slow->take();
    BOOST_TEST_REQUIRE(run_until([&] { return !slow->waiting.empty(); })); // its key
    BOOST_TEST(!wait_status(1, from, state_is(ProcessState::ready), 500ms).has_value());
    slow->take();
    BOOST_TEST(wait_status(1, from, state_is(ProcessState::ready)).has_value());

    // Its supervisor goes before it was recorded: it ends without having begun.
    auto const second_dir = data_dir();
    allow("login", ProcessKind::login, second_dir);
    auto const second = start(2, "login", 0, Restart::on_failure);
    BOOST_REQUIRE(second.has_value());
    stop_supervisor();
    BOOST_TEST(run_until([&] { return !alive(*second); }));
    BOOST_TEST(pids(second_dir).empty());
}

// Why a service cannot start is told at once: it may end before the disk took its key.
BOOST_FIXTURE_TEST_CASE(why_it_cannot_start_does_not_wait_for_the_disk, World)
{
    auto const dir = data_dir();
    allow("login", ProcessKind::login, dir);
    std::ofstream{dir / "refuse_once"} << "";
    slow = std::make_unique<SlowStore>(records());
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(1, "login", 0, Restart::on_failure).has_value());
    BOOST_TEST_REQUIRE(slow->waiting.size() == 1u);
    slow->take(); // it begins; its key is never written
    auto const why = wait_status(1, from, state_is(ProcessState::not_ready));
    BOOST_TEST_REQUIRE(why.has_value());
    BOOST_TEST(why->detail == "a setting is wrong");
}

// A disk that takes nothing does not keep a service down.
BOOST_FIXTURE_TEST_CASE(a_process_does_not_wait_for_ever_to_be_recorded, World)
{
    allow("store", ProcessKind::store, data_dir());
    slow = std::make_unique<SlowStore>(records());
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(1, "store", 0, Restart::on_failure).has_value());
    BOOST_TEST(wait_status(1, from, state_is(ProcessState::ready), 2 * Supervisor::longest_record + 10s).has_value());
}

// Told to stop just before the supervisor is held: the time it has to end begins when it can be heard.
BOOST_FIXTURE_TEST_CASE(a_stop_keeps_its_time_when_the_supervisor_is_held, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(1, "store", 0, Restart::on_failure).has_value());
    BOOST_REQUIRE(wait_status(1, from, state_is(ProcessState::ready)).has_value());
    BOOST_REQUIRE(supervisor->stop_child(1, link::StopMode::graceful, 400ms).has_value());
    std::this_thread::sleep_for(480ms); // less than what makes the service leave
    auto const stopped = wait_status(1, from, state_is(ProcessState::stopped));
    BOOST_REQUIRE(stopped.has_value());
    BOOST_TEST(stopped->exit_code == 0, stopped->detail); // by itself, not killed
}

// A supervisor that is always late still sees a freeze.
BOOST_FIXTURE_TEST_CASE(a_late_supervisor_still_kills_what_is_frozen, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    touch(dir / "freeze_once"); // for 20 s
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const first = start(1, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(first.has_value());
    BOOST_REQUIRE(wait_status(1, from, state_is(ProcessState::ready)).has_value());
    auto const frozen_at = std::chrono::steady_clock::now();
    while (alive(*first) && std::chrono::steady_clock::now() - frozen_at < 15s)
    {
        std::this_thread::sleep_for(400ms);
        run_for(30ms);
    }
    BOOST_TEST(!alive(*first));
    auto const back = wait_status(1, from, [&](const ProcessStatus& status) { return status.state == ProcessState::ready && status.pid != *first; });
    BOOST_TEST(back.has_value());
}

// A working thread that stops showing life makes the service frozen, though its link still beats.
BOOST_FIXTURE_TEST_CASE(a_stuck_thread_freezes_the_service, World)
{
    auto const dir = data_dir();
    touch(dir / "stuck_once");
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    auto const frozen = wait_status(2, from, [](const ProcessStatus& status) {
        return status.state == ProcessState::stopping && contains(status.detail, "frozen") &&
               contains(status.detail, "worker");
    });
    BOOST_REQUIRE(frozen.has_value());
    auto const crashed = wait_status(2, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(crashed->exit_code == 0); // it stopped cleanly when told to: its other threads were fine
    BOOST_TEST(contains(crashed->detail, "frozen"));
    auto const back = wait_status(2, from, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid != *started;
    });
    BOOST_REQUIRE(back.has_value());
}

BOOST_FIXTURE_TEST_CASE(a_memory_alarm_above_the_threshold, World)
{
    settings.memory_alert_mb = 1;
    allow("store", ProcessKind::store, data_dir());
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    BOOST_REQUIRE(start(2, "store", 0, Restart::on_failure).has_value());
    auto const alarm = wait_status(2, from, [](const ProcessStatus& status) { return status.memory_alarm; });
    BOOST_REQUIRE(alarm.has_value());
    BOOST_TEST(alarm->memory_mb > 1u);
    BOOST_TEST(contains(alarm->detail, "memory.alert_mb = 1"));
}

BOOST_FIXTURE_TEST_CASE(a_process_that_grows_after_it_is_ready_reports_its_new_size, World)
{
    auto const dir = data_dir();
    std::ofstream{dir / "grow_mb"} << 64;
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const from = mark();
    BOOST_REQUIRE(start(7, "tbc", 2).has_value());
    auto const ready = wait_status(7, from, state_is(ProcessState::ready));
    BOOST_REQUIRE(ready.has_value());
    // Measured from its size when ready: under ASan, the pages of its program alone (mapped from the file) come near
    // 64 MB, and grow with the code linked in.
    auto const before = ready->memory_mb;
    auto const grown = wait_status(7, from, [before](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.memory_mb >= before + 60u;
    });
    BOOST_REQUIRE(grown.has_value());
    BOOST_TEST(!grown->memory_alarm);
}

BOOST_FIXTURE_TEST_CASE(the_centre_adds_its_own_lines_to_the_block, World)
{
    auto const dir = data_dir();
    allow("login", ProcessKind::login, dir);
    prepare_launch = [](const ChildRecord& child, LaunchInfo& block) -> cm::expected<void, std::string> {
        block.extra.emplace_back("service_key", "the-" + std::string{link::to_string(child.kind)} + "-key");
        return {};
    };
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(1, "login", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    BOOST_REQUIRE(wait_status(1, from, state_is(ProcessState::ready)));
    auto const block = LaunchInfo::parse(read(dir / ("block." + std::to_string(*started))));
    BOOST_REQUIRE(block.has_value());
    BOOST_TEST(block->extra_value("service_key").value_or("") == "the-login-key");
    BOOST_TEST(read(dir / ("flag." + std::to_string(*started))) == "--supervised");

    // A hook that fails stops the launch.
    prepare_launch = nullptr;
    allow("store", ProcessKind::store, dir);
    stop_supervisor();
    prepare_launch = [](const ChildRecord&, LaunchInfo&) -> cm::expected<void, std::string> {
        return cm::unexpected(std::string{"no key for it"});
    };
    start_supervisor(link::PeerRole::supervisor);
    auto const refused = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error().code == link::ProcessOrderCode::launch_failed));
    BOOST_TEST(contains(refused.error().detail, "no key for it"));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(readoption)

BOOST_FIXTURE_TEST_CASE(a_restarted_supervisor_readopts_its_children, World)
{
    use_sqlite(data_dir());
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    auto const pid = *started;
    auto const ready = wait_status(2, from, state_is(ProcessState::ready));
    BOOST_REQUIRE(ready.has_value());
    auto const port = supervisor->port();

    // The supervisor goes; the child stays.
    stop_supervisor();
    reopen_sqlite(); // a new program: the records come back from its database
    run_for(500ms);
    BOOST_REQUIRE(alive(pid));

    auto const after = mark();
    start_supervisor(link::PeerRole::supervisor);
    BOOST_TEST(supervisor->port() == port);
    auto const readopted = wait_status(2, after, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid == *started;
    });
    BOOST_REQUIRE(readopted.has_value());
    BOOST_TEST((readopted->keys == ready->keys));
    BOOST_TEST(pids(dir).size() == 1u); // the same process, not a new one

    // The same order (the supervisor asks for its services at every start) is the same child.
    auto const again = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(again.has_value());
    BOOST_TEST(*again == *started);

    // And the new supervisor commands it.
    auto const before_stop = mark();
    BOOST_REQUIRE(supervisor->stop_child(2, link::StopMode::graceful, 5s).has_value());
    BOOST_REQUIRE(wait_status(2, before_stop, state_is(ProcessState::stopped)));
    BOOST_TEST(!alive(pid));
}

BOOST_FIXTURE_TEST_CASE(a_child_that_died_while_its_supervisor_was_away, World)
{
    auto const dir = data_dir();
    allow("tbc", ProcessKind::map, dir);
    allow("store", ProcessKind::store, dir);
    start_supervisor();
    auto from = mark();
    auto const map = start(7, "tbc", 2);
    BOOST_REQUIRE(map.has_value());
    BOOST_REQUIRE(wait_status(7, from, state_is(ProcessState::ready)));
    stop_supervisor();
    platform::kill_process(*map);
    BOOST_REQUIRE(run_until([&] { return !alive(*map); }));

    // A node: reported, never restarted.
    from = mark();
    start_supervisor();
    auto const crashed = wait_status(7, from, state_is(ProcessState::crashed));
    BOOST_REQUIRE(crashed.has_value());
    BOOST_TEST(contains(crashed->detail, "while its supervisor was away"), crashed->detail);
    run_for(300ms);
    BOOST_TEST(pids(dir).size() == 1u);
    BOOST_TEST(records().children()->empty());
    stop_supervisor();

    // the supervisor: restarted.
    start_supervisor(link::PeerRole::supervisor);
    from = mark();
    auto const service = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(service.has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::ready)));
    stop_supervisor();
    platform::kill_process(*service);
    BOOST_REQUIRE(run_until([&] { return !alive(*service); }));
    from = mark();
    start_supervisor(link::PeerRole::supervisor);
    auto const back = wait_status(2, from, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid != *service;
    });
    BOOST_REQUIRE(back.has_value());
}

BOOST_FIXTURE_TEST_CASE(an_ordered_stop_survives_a_restart_of_the_supervisor, World)
{
    auto const dir = data_dir();
    touch(dir / "ignore_stop"); // it does not stop: the restarted supervisor must still end it, and not restart it
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::ready)));
    BOOST_REQUIRE(supervisor->stop_child(2, link::StopMode::graceful, 60s).has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::stopping)));
    stop_supervisor();
    BOOST_REQUIRE(records().children()->front().stop_ordered);

    auto const after = mark();
    start_supervisor(link::PeerRole::supervisor);
    auto const stopped = wait_status(2, after, state_is(ProcessState::stopped));
    BOOST_REQUIRE(stopped.has_value());
    BOOST_TEST(stopped->exit_code == -9); // it ignored the message again: killed after the grace
    run_for(300ms);
    BOOST_TEST(pids(dir).size() == 1u); // never restarted
    BOOST_TEST(records().children()->empty());
}

// Told to stop, it ended, and its supervisor went before it had noted that end: it stays stopped.
BOOST_FIXTURE_TEST_CASE(a_child_that_ended_as_ordered_while_its_supervisor_was_away_is_not_brought_back, World)
{
    allow("store", ProcessKind::store, data_dir());
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const pid = start(1, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(pid.has_value());
    BOOST_REQUIRE(wait_status(1, from, state_is(ProcessState::ready)).has_value());
    stop_supervisor();
    kill_child(*pid);
    auto kept = records().children().value().front();
    kept.stop_ordered = true;
    BOOST_REQUIRE(records().put_child(kept).has_value());
    auto const back = mark();
    start_supervisor(link::PeerRole::supervisor);
    run_for(500ms); // a failure would be restarted after 50 ms
    BOOST_REQUIRE(statuses.size() == back + 1);
    BOOST_TEST((statuses.back().state == ProcessState::stopped));
    BOOST_TEST(records().children().value().empty());
}

BOOST_FIXTURE_TEST_CASE(stop_all_stops_every_child, World)
{
    auto const dir = data_dir();
    allow("tbc", ProcessKind::map, dir);
    start_supervisor();
    auto const from = mark();
    BOOST_REQUIRE(start(7, "tbc", 2).has_value());
    BOOST_REQUIRE(start(8, "tbc", 3).has_value());
    BOOST_REQUIRE(wait_status(7, from, state_is(ProcessState::ready)));
    BOOST_REQUIRE(wait_status(8, from, state_is(ProcessState::ready)));
    bool done = false;
    supervisor->stop_all([&] { done = true; });
    BOOST_REQUIRE(run_until([&] { return done; }));
    BOOST_TEST(wait_status(7, from, state_is(ProcessState::stopped)).has_value());
    BOOST_TEST(wait_status(8, from, state_is(ProcessState::stopped)).has_value());
    for (auto const pid : pids(dir))
        BOOST_TEST(!alive(pid));
    auto const refused = start(9, "tbc", 2);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error().code == link::ProcessOrderCode::unavailable));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(killed_supervisor)

namespace
{

// The status lines the test supervisor wrote: (id, state, pid).
struct Line
{
    std::uint64_t id = 0;
    int state = 0;
    std::uint32_t pid = 0;
};

std::vector<Line> status_lines(const fs::path& dir)
{
    std::vector<Line> lines;
    std::ifstream in{dir / "statuses"};
    Line line;
    while (in >> line.id >> line.state >> line.pid)
        lines.push_back(line);
    return lines;
}

} // namespace

// the supervisor killed with SIGKILL: its services live on in their own sessions; started again, it re-adopts them by pid
// and start time, re-pins their keys, and they reconnect to it.
BOOST_FIXTURE_TEST_CASE(a_supervisor_killed_with_sigkill_readopts_its_children_when_started_again, World)
{
    auto const dir = data_dir();
    auto const ready = [&](std::size_t from, std::optional<std::uint32_t> pid) -> std::optional<std::uint32_t> {
        auto const lines = status_lines(dir);
        for (auto i = from; i < lines.size(); ++i)
            if (lines[i].id == 2 && lines[i].state == static_cast<int>(ProcessState::ready) &&
                (!pid || lines[i].pid == *pid))
                return lines[i].pid;
        return std::nullopt;
    };

    auto const start_one = [&](std::vector<std::string> words) {
        words.insert(words.begin(), {dir.string(), program("cm_supervise_fake_child").string()});
        auto const launched = launch({.program = program("cm_supervise_test_supervisor"), .arguments = std::move(words), .working_dir = {}, .input = {}, .output = dir / "supervisor.log"});
        BOOST_REQUIRE_MESSAGE(launched.has_value(), (launched ? std::string{} : launched.error()));
        return launched->pid;
    };
    auto const first = start_one({"--start"});
    std::optional<std::uint32_t> child;
    BOOST_REQUIRE_MESSAGE(run_until([&] { return (child = ready(0, std::nullopt)).has_value(); }), read(dir / "supervisor.log"));

    kill_child(first);
    run_for(500ms); // the child has lost its supervisor
    BOOST_REQUIRE(alive(*child));

    auto const before = status_lines(dir).size();
    auto const second = start_one({});
    auto const readopted = run_until([&] { return ready(before, *child).has_value(); });
    touch(dir / "leave"); // it detaches: the child stays
    BOOST_TEST(run_until([&] { return platform::check_process(second, 0).liveness != platform::Liveness::running; }));
    BOOST_TEST(readopted, "it was not adopted again: " << read(dir / "supervisor.log"));
    BOOST_TEST(alive(*child));
    BOOST_TEST(pids(dir / "data").size() == 1u); // the same process, never a new one
    platform::kill_process(*child);
    BOOST_TEST(run_until([&] { return !alive(*child); }));
}

BOOST_AUTO_TEST_SUITE_END()

// The supervision port : chosen outside the ephemeral ports, kept; taken at a
// restart, replaced when nothing needs it, waited for when children do, replaced after the freeze timeout.
BOOST_AUTO_TEST_SUITE(supervision_port)

namespace
{

// Another program holding a port on loopback (listening: a supervisor cannot bind it, SO_REUSEADDR or not).
struct PortHolder
{
    explicit PortHolder(asio::io_context& io, std::uint16_t port)
        : acceptor{io, asio::ip::tcp::endpoint{asio::ip::make_address("127.0.0.1"), port}}
    {
    }
    asio::ip::tcp::acceptor acceptor;
};

} // namespace

BOOST_FIXTURE_TEST_CASE(the_port_is_chosen_outside_the_ephemeral_ports_and_kept, World)
{
    start_supervisor();
    auto const port = supervisor->port();
    BOOST_TEST(port >= 10'000u);
    BOOST_TEST(!ports.contains(port));
    BOOST_TEST(records().listen_port()->value_or(0) == port);
}

BOOST_FIXTURE_TEST_CASE(a_kept_port_among_the_ephemeral_ones_is_moved_when_nothing_runs, World)
{
    std::uint16_t inside = 40'000;
    for (;; ++inside) // one that is free now
    {
        boost::system::error_code taken;
        asio::ip::tcp::acceptor probe{io, asio::ip::tcp::v4()};
        if (!probe.bind({asio::ip::make_address("127.0.0.1"), inside}, taken))
            break;
    }
    BOOST_REQUIRE(ports.contains(inside));
    BOOST_REQUIRE(records().set_listen_port(inside).has_value());
    start_supervisor();
    BOOST_TEST(supervisor->port() != inside);
    BOOST_TEST(!ports.contains(supervisor->port()));
    BOOST_TEST(records().listen_port()->value_or(0) == supervisor->port());
}

// Some machines give any port to anyone (seen on Windows: 1024 to 65534): none is safe, the one of the system does, and there
// is nothing to win by leaving it at each start.
BOOST_FIXTURE_TEST_CASE(where_no_port_is_safe_one_is_taken_and_kept, World)
{
    ports = {1024, 65535};
    start_supervisor();
    auto const port = supervisor->port();
    BOOST_TEST(port != 0u);
    stop_supervisor();
    start_supervisor();
    BOOST_TEST(supervisor->port() == port);
}

BOOST_FIXTURE_TEST_CASE(a_kept_port_taken_with_nothing_to_readopt_is_replaced, World)
{
    start_supervisor();
    auto const kept = supervisor->port();
    stop_supervisor();
    PortHolder const other{io, kept};
    start_supervisor();
    BOOST_TEST(supervisor->listening());
    BOOST_TEST(supervisor->port() != kept);
    BOOST_TEST(!ports.contains(supervisor->port()));
    BOOST_TEST(records().listen_port()->value_or(0) == supervisor->port());
}

BOOST_FIXTURE_TEST_CASE(a_kept_port_taken_while_children_run_is_waited_for, World)
{
    settings.freeze_timeout = 5'000ms; // the port comes back well within it
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::ready)));
    auto const kept = supervisor->port();
    stop_supervisor();

    auto other = std::make_unique<PortHolder>(io, kept);
    auto const after = mark();
    start_supervisor(link::PeerRole::supervisor);
    // It waits for its port, without blocking: no listener, launches refused for now.
    BOOST_TEST(!supervisor->listening());
    BOOST_TEST(supervisor->port() == 0u);
    auto const refused = start(3, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error().code == link::ProcessOrderCode::unavailable));
    run_for(1'500ms); // more than a retry; the child is not frozen for being away
    BOOST_TEST(alive(*started));
    other.reset(); // the other program lets the port go

    // Back on the same port: the child comes back to it, the same process.
    BOOST_REQUIRE(run_until([&] { return supervisor->listening(); }));
    BOOST_TEST(supervisor->port() == kept);
    auto const back = wait_status(2, after, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid == *started;
    });
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST(pids(dir).size() == 1u);
    BOOST_TEST(records().listen_port()->value_or(0) == kept);
}

BOOST_FIXTURE_TEST_CASE(a_port_still_taken_after_the_freeze_timeout_is_replaced, World)
{
    auto const dir = data_dir();
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::ready)));
    auto const kept = supervisor->port();
    stop_supervisor();

    PortHolder const other{io, kept}; // for good
    auto const after = mark();
    start_supervisor(link::PeerRole::supervisor);
    BOOST_TEST(!supervisor->listening());
    // After process.freeze_timeout_ms (1 s here): a new port; the child, which knows the old one only, is stopped
    // (killed), and restarted (the supervisor's policy) with a block that names the new port.
    auto const restarted = wait_status(2, after, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid != *started;
    });
    BOOST_REQUIRE(restarted.has_value());
    BOOST_TEST(supervisor->listening());
    BOOST_TEST(supervisor->port() != kept);
    BOOST_TEST(!ports.contains(supervisor->port()));
    BOOST_TEST(records().listen_port()->value_or(0) == supervisor->port());
    BOOST_TEST(!alive(*started));
    auto const block = LaunchInfo::parse(read(dir / ("block." + std::to_string(restarted->pid))));
    BOOST_REQUIRE(block.has_value());
    BOOST_TEST(block->identities.front().invitation.port == supervisor->port());
}

// With a port file, the children follow a supervisor that had to move: the same process comes back to the new port.
BOOST_FIXTURE_TEST_CASE(a_supervisor_that_moves_is_followed_through_its_port_file, World)
{
    auto const dir = data_dir();
    port_file = dir / u8"le port  du été.txt"; // two spaces, an accent: any path
    allow("store", ProcessKind::store, dir);
    start_supervisor(link::PeerRole::supervisor);
    BOOST_TEST(read_port_file(port_file).value_or(0) == supervisor->port());
    auto const from = mark();
    auto const started = start(2, "store", 0, Restart::on_failure);
    BOOST_REQUIRE(started.has_value());
    BOOST_REQUIRE(wait_status(2, from, state_is(ProcessState::ready)));
    auto const block = LaunchInfo::parse(read(dir / ("block." + std::to_string(*started))));
    BOOST_REQUIRE(block.has_value());
    BOOST_TEST(decode_text(block->extra_value(port_file_key).value_or("")).value_or("") == cm::paths::to_utf8(port_file));
    auto const kept = supervisor->port();
    stop_supervisor();

    PortHolder const other{io, kept}; // for good
    auto const after = mark();
    start_supervisor(link::PeerRole::supervisor);
    BOOST_TEST(!supervisor->listening());
    // After process.freeze_timeout_ms (1 s here): a new port, written in the file; the child reads it once its attempt
    // to the old port (held by the other program) times out, and comes back: the same process.
    auto const back = wait_status(2, after, [&](const ProcessStatus& status) {
        return status.state == ProcessState::ready && status.pid == *started;
    });
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST(supervisor->port() != kept);
    BOOST_TEST(read_port_file(port_file).value_or(0) == supervisor->port());
    BOOST_TEST(alive(*started));
    BOOST_TEST(pids(dir).size() == 1u);
    run_for(1'500ms); // more than the freeze timeout: it stays
    BOOST_TEST(alive(*started));
}

BOOST_AUTO_TEST_SUITE_END()

// When the memory of a child is worth a status.
BOOST_AUTO_TEST_SUITE(memory_tracker)

BOOST_AUTO_TEST_CASE(a_size_sent_in_the_middle_of_a_growth_is_corrected_once_it_settles)
{
    // The sequence seen under load: ready at 11 MB; a sample at 62 MB while the process grows (sent: 63 MB, read
    // again for the status); it ends at 75 MB, 12 MB further.
    MemoryTracker memory;
    BOOST_TEST(!memory.sample(11));
    memory.reported(11);
    BOOST_TEST(memory.sample(62));
    memory.reported(63);
    BOOST_TEST(!memory.sample(75)); // still moving
    BOOST_TEST(memory.sample(75));  // settled: shown
    memory.reported(75);
    BOOST_TEST(!memory.sample(75)); // then quiet
    BOOST_TEST(!memory.sample(76));
    BOOST_TEST(!memory.sample(76));
}

BOOST_AUTO_TEST_CASE(a_change_under_the_threshold_after_a_settled_size_is_not_reported)
{
    // Two separate changes: the second, under 16 MB, is not worth a status (the threshold), once the first has
    // settled where it was reported.
    MemoryTracker memory;
    memory.reported(60); // ready
    BOOST_TEST(!memory.sample(60));
    BOOST_TEST(memory.sample(113));
    memory.reported(113);
    BOOST_TEST(!memory.sample(113));
    BOOST_TEST(!memory.sample(125));
    BOOST_TEST(!memory.sample(126));
    BOOST_TEST(!memory.sample(126));
    BOOST_TEST(memory.sample(129)); // 16 MB away
}

BOOST_AUTO_TEST_CASE(a_jump_between_two_samples_gives_one_status)
{
    MemoryTracker memory;
    BOOST_TEST(!memory.sample(11));
    memory.reported(11);
    BOOST_TEST(memory.sample(75));
    memory.reported(75);
    BOOST_TEST(!memory.sample(75));
    BOOST_TEST(!memory.sample(75));
    // A status sent between samples (a change of state) with a size that moved: corrected once it settles.
    memory.reported(90);
    BOOST_TEST(!memory.sample(95));
    BOOST_TEST(memory.sample(95));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(orders)

BOOST_AUTO_TEST_CASE(acknowledgements)
{
    cm::expected<std::uint32_t, OrderError> const started{4242u};
    auto const done = acknowledge(7, started);
    BOOST_TEST(done.command_id == 7u);
    BOOST_TEST((done.result == link::CommandResult::done));
    BOOST_TEST(done.value == 4242u);
    cm::expected<void, OrderError> const unknown{
        cm::unexpected(OrderError{link::CommandResult::stale, link::ProcessOrderCode::unknown_process, "gone"})};
    auto const stale = acknowledge(8, unknown);
    BOOST_TEST((stale.result == link::CommandResult::stale));
    BOOST_TEST(stale.code == static_cast<std::uint16_t>(link::ProcessOrderCode::unknown_process));
    BOOST_TEST(stale.detail == "gone");
}

BOOST_AUTO_TEST_SUITE_END()
