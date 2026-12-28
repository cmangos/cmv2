// SPDX-License-Identifier: MIT
// kill -9: a child process writes through the writer and reports each durable callback on a pipe; the test kills it
// at a random moment, reopens the database, and checks that every acknowledged job is there. Many times.
//
// CM_STORE_KILL_RUNS sets the number of kills (20 by default).
#include <boost/test/unit_test.hpp>

#include "WriterHelpers.h"

#include <cm/store/Writer.h>

#ifndef _WIN32
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>

using namespace cm::store;
using namespace std::chrono_literals;
using cm::store::test::explain;
using cm::store::test::make_table_db;
using cm::store::test::TempDir;

#ifndef _WIN32

namespace
{

// 20 kill -9, or CM_STORE_KILL_RUNS.
int kill_runs()
{
    char const* const runs = std::getenv("CM_STORE_KILL_RUNS");
    return runs != nullptr ? std::max(1, std::atoi(runs)) : 20;
}

void write_all(int fd, void const* data, std::size_t size)
{
    auto const* bytes = static_cast<unsigned char const*>(data);
    while (size > 0)
    {
        auto const n = ::write(fd, bytes, size);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            ::_exit(3);
        }
        bytes += n;
        size -= static_cast<std::size_t>(n);
    }
}

// The child: writes rows base+1, base+2... as fast as the writer takes them, and one job in 50 fails on purpose.
// Each durable success is written to `fd` (8 bytes). Never returns.
[[noreturn]] void child(std::filesystem::path const& path, std::int64_t base, int fd, std::uint32_t seed)
{
    WriterOptions options;
    options.batch_window = std::chrono::milliseconds(1 + seed % 5);
    options.passive_checkpoint_pages = 50; // checkpoints often, so kills land in them too
    options.truncate_checkpoint_pages = 100;
    auto writer = Writer::open(path, options);
    if (!writer)
        ::_exit(2);
    std::int64_t next = base;
    while (true)
    {
        for (int i = 0; i < 20; ++i)
        {
            auto const value = ++next;
            Job job;
            bool const fail = value % 50 == 0;
            job.body = [value, fail](Database& db) -> cm::expected<void, Error> {
                auto const done = db.exec("INSERT INTO t (id, v) VALUES (?1, ?2)", value, value);
                if (!done)
                    return cm::unexpected(done.error());
                if (fail)
                    return cm::unexpected(Error{ErrorKind::constraint, 0, "refused on purpose"});
                return {};
            };
            job.done = [value, fd](JobResult result) {
                if (result.status)
                    write_all(fd, &value, sizeof value);
            };
            job.bytes = 16;
            job.urgent = value % 97 == 0;
            (*writer)->post(std::move(job));
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

// Reads 8-byte values from `fd` until `deadline` (or EOF when the deadline is max), or until there is one, with `first_only`.
void drain(int fd, std::vector<std::int64_t>& out, std::vector<unsigned char>& partial,
    std::chrono::steady_clock::time_point deadline, bool first_only = false)
{
    while (!first_only || out.empty())
    {
        int timeout_ms = -1;
        if (deadline != std::chrono::steady_clock::time_point::max())
        {
            auto const left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (left.count() <= 0)
                return;
            timeout_ms = static_cast<int>(left.count());
        }
        pollfd p{fd, POLLIN, 0};
        int const ready = ::poll(&p, 1, timeout_ms);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0)
            return;
        unsigned char buffer[4096];
        auto const n = ::read(fd, buffer, sizeof buffer);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return; // EOF: the child is gone
        partial.insert(partial.end(), buffer, buffer + n);
        std::size_t used = 0;
        while (partial.size() - used >= sizeof(std::int64_t))
        {
            std::int64_t value = 0;
            std::memcpy(&value, partial.data() + used, sizeof value);
            out.push_back(value);
            used += sizeof value;
        }
        partial.erase(partial.begin(), partial.begin() + static_cast<std::ptrdiff_t>(used));
    }
}

} // namespace

BOOST_AUTO_TEST_SUITE(store_crash)

BOOST_AUTO_TEST_CASE(every_acknowledged_job_survives_kill_9)
{
    TempDir dir;
    auto const path = make_table_db(dir, "crash.db");
    std::mt19937 random{20261215};
    std::uniform_int_distribution<int> delay_ms{5, 80};
    std::vector<std::int64_t> all_acked;
    int const runs = kill_runs();
    std::size_t acked_total = 0;
    int runs_with_acks = 0;
    for (int run = 0; run < runs; ++run)
    {
        int fds[2];
        BOOST_REQUIRE(::pipe(fds) == 0);
        std::int64_t const base = static_cast<std::int64_t>(run + 1) * 10'000'000;
        auto const seed = static_cast<std::uint32_t>(random());
        pid_t const pid = ::fork();
        BOOST_REQUIRE(pid >= 0);
        if (pid == 0)
        {
            ::close(fds[0]);
            child(path, base, fds[1], seed);
        }
        ::close(fds[1]);
        std::vector<std::int64_t> acked;
        std::vector<unsigned char> partial;
        // One run in five is killed while it opens the database, or soon after. The others are killed while they write, however slow
        // the disk is: their delay begins at the first acknowledgement.
        bool const is_early = run % 5 == 4;
        if (!is_early)
        {
            drain(fds[0], acked, partial, std::chrono::steady_clock::now() + 60s, true);
            BOOST_TEST(!acked.empty(), "run " << run << ": nothing was acknowledged");
        }
        drain(fds[0], acked, partial, std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms(random)));
        ::kill(pid, SIGKILL);
        int status = 0;
        ::waitpid(pid, &status, 0);
        drain(fds[0], acked, partial, std::chrono::steady_clock::time_point::max());
        ::close(fds[0]);
        BOOST_REQUIRE_MESSAGE(WIFSIGNALED(status), "the child ended on its own: " << status);

        // Every acknowledged row of this run is there.
        auto db = Database::open(path, {.create = false});
        BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
        std::set<std::int64_t> present;
        auto rows = db->query("SELECT id FROM t WHERE id > ?1 AND id < ?2", base, base + 10'000'000);
        BOOST_REQUIRE(rows.has_value());
        while (rows->next().value_or(false))
            present.insert(rows->int64(0));
        std::size_t missing = 0;
        for (auto const value : acked)
            missing += present.contains(value) ? 0 : 1;
        BOOST_REQUIRE_MESSAGE(missing == 0, "run " << run << ": " << missing << " acknowledged rows lost");
        // Refused jobs never left anything.
        auto const refused = db->scalar_int64("SELECT count(*) FROM t WHERE id > ?1 AND id < ?2 AND id % 50 = 0", base,
            base + 10'000'000);
        BOOST_REQUIRE(refused.has_value());
        BOOST_REQUIRE_EQUAL(refused->value_or(-1), 0);
        if (run % 25 == 0)
        {
            auto check = db->query("PRAGMA integrity_check");
            BOOST_REQUIRE(check.has_value() && check->next().value_or(false));
            BOOST_REQUIRE_EQUAL(check->text(0), "ok");
        }
        acked_total += acked.size();
        runs_with_acks += acked.empty() ? 0 : 1;
        all_acked.insert(all_acked.end(), acked.begin(), acked.end());
    }
    // And nothing acknowledged in an earlier run was lost later (WAL recovery, checkpoints after a kill).
    auto db = Database::open(path, {.create = false});
    BOOST_REQUIRE(db.has_value());
    std::set<std::int64_t> present;
    auto rows = db->query("SELECT id FROM t");
    BOOST_REQUIRE(rows.has_value());
    while (rows->next().value_or(false))
        present.insert(rows->int64(0));
    for (auto const value : all_acked)
        BOOST_REQUIRE(present.contains(value));
    BOOST_TEST_MESSAGE("kill -9: " << runs << " runs, " << runs_with_acks << " with acknowledgements, " << acked_total
                                   << " acknowledged rows, all present");
    BOOST_TEST(runs_with_acks >= runs - runs / 5);
}

BOOST_AUTO_TEST_SUITE_END()

#endif
