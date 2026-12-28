// SPDX-License-Identifier: MIT
// The writer thread: batches and order, a failing job alone, durable callbacks, slow syncs, degraded mode,
// checkpoints, stop.
#include <boost/test/unit_test.hpp>

#include "WriterHelpers.h"

#include <cm/store/ReadPool.h>
#include <cm/store/Vfs.h>
#include <cm/store/Writer.h>

#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <set>

using namespace cm::store;
using namespace std::chrono_literals;
using cm::store::test::count_rows;
using cm::store::test::eventually;
using cm::store::test::explain;
using cm::store::test::insert_job;
using cm::store::test::make_table_db;
using cm::store::test::Results;
using cm::store::test::TempDir;

namespace
{

std::unique_ptr<Writer> open_writer(std::filesystem::path const& path, WriterOptions options = {})
{
    auto writer = Writer::open(path, std::move(options));
    BOOST_REQUIRE_MESSAGE(writer.has_value(), explain(writer));
    return std::move(*writer);
}

struct FaultGuard
{
    FaultGuard() = default;
    FaultGuard(FaultGuard const&) = delete;
    FaultGuard& operator=(FaultGuard const&) = delete;
    ~FaultGuard() { vfs::clear_faults(); }
};

// Records the writer's states, from its thread.
struct StateLog
{
    std::mutex mutex;
    std::vector<WriterState> states;

    std::function<void(WriterState const&)> callback()
    {
        return [this](WriterState const& state) {
            std::lock_guard const lock{mutex};
            states.push_back(state);
        };
    }
    bool saw(WriterHealth health, DegradedReason reason)
    {
        std::lock_guard const lock{mutex};
        for (auto const& state : states)
        {
            if (state.health == health && state.reason == reason)
                return true;
        }
        return false;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(store_writer)

BOOST_AUTO_TEST_CASE(jobs_are_batched_and_run_in_order)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path);
    Results results;
    std::mutex order_mutex;
    std::vector<std::int64_t> applied; // the order the bodies ran in
    constexpr int count = 2000;
    for (int i = 1; i <= count; ++i)
    {
        Job job = insert_job(i, i * 10, results.collector());
        auto body = std::move(job.body);
        job.body = [&, i, body = std::move(body)](Database& db) mutable {
            {
                std::lock_guard const lock{order_mutex};
                applied.push_back(i);
            }
            return body(db);
        };
        auto const ticket = writer->post(std::move(job));
        BOOST_TEST(ticket == static_cast<Ticket>(i));
    }
    BOOST_REQUIRE(results.wait_for(count));
    auto const all = results.take();
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        BOOST_TEST(all[i].ticket == i + 1); // callbacks in ticket order (same completion thread)
        BOOST_TEST(all[i].status.has_value());
        BOOST_TEST(all[i].batch > 0);
    }
    BOOST_TEST(applied.size() == static_cast<std::size_t>(count));
    BOOST_TEST(std::is_sorted(applied.begin(), applied.end()));
    BOOST_TEST(writer->committed() == static_cast<Ticket>(count));
    auto const stats = writer->stats();
    BOOST_TEST(stats.jobs == static_cast<std::uint64_t>(count));
    BOOST_TEST(stats.batches < static_cast<std::uint64_t>(count)); // grouped
    BOOST_TEST(stats.batch_jobs_max > 1U);
    BOOST_TEST(stats.syncs > 0U);
    BOOST_TEST(stats.commit_ms_p50 > 0.0);
    writer->stop();
    BOOST_TEST(count_rows(path) == count);
}

BOOST_AUTO_TEST_CASE(a_commit_of_nothing_is_not_a_time)
{
    TempDir dir;
    auto writer = open_writer(make_table_db(dir));
    Results results;
    Job nothing;
    nothing.body = [](Database&) { return cm::expected<void, Error>{}; };
    nothing.done = results.collector();
    writer->post(std::move(nothing));
    BOOST_REQUIRE(results.wait_for(1));
    auto stats = writer->stats();
    BOOST_TEST(stats.batches == 1U);
    BOOST_TEST(stats.commit_ms_max == 0.0);
    writer->post(insert_job(1, 10, results.collector()));
    BOOST_REQUIRE(results.wait_for(2));
    stats = writer->stats();
    BOOST_TEST(stats.batches == 2U);
    BOOST_TEST(stats.commit_ms_p50 > 0.0);
    BOOST_TEST(stats.commit_ms_p50 == stats.commit_ms_max); // the only one
    writer->stop();
}

BOOST_AUTO_TEST_CASE(a_failing_job_is_rolled_back_alone)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    // A long window: all the jobs below land in one batch.
    auto writer = open_writer(path, {.batch_window = 500ms});
    Results results;
    for (int i = 1; i <= 10; ++i)
    {
        if (i == 5)
        {
            Job bad;
            bad.body = [](Database& db) -> cm::expected<void, Error> {
                // Writes, then fails: its first write must not survive.
                if (auto const first = db.exec("INSERT INTO t (id, v) VALUES (500, 1)"); !first)
                    return cm::unexpected(first.error());
                auto const second = db.exec("INSERT INTO t (id, v) VALUES (1, 1)"); // duplicate key
                if (!second)
                    return cm::unexpected(second.error());
                return {};
            };
            bad.done = results.collector();
            writer->post(std::move(bad));
        }
        else
            writer->post(insert_job(i, i, results.collector()));
    }
    BOOST_REQUIRE(results.wait_for(10));
    auto const all = results.take();
    std::set<std::uint64_t> batches;
    for (auto const& result : all)
    {
        batches.insert(result.batch);
        if (result.ticket == 5)
        {
            BOOST_REQUIRE(!result.status.has_value());
            BOOST_TEST((result.status.error().kind == ErrorKind::constraint));
        }
        else
            BOOST_TEST(result.status.has_value());
    }
    BOOST_TEST(batches.size() == 1U);
    BOOST_TEST(writer->stats().failed_jobs == 1U);
    writer->stop();
    BOOST_TEST(count_rows(path) == 9);
    BOOST_TEST(count_rows(path, "id = 500") == 0);
}

BOOST_AUTO_TEST_CASE(the_durable_callback_comes_after_the_commit)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.batch_window = 200ms});
    std::promise<std::pair<std::int64_t, Ticket>> seen;
    auto const start = std::chrono::steady_clock::now();
    auto const ticket = writer->post(insert_job(1, 42, [&](JobResult result) {
        // Another connection sees the row: it is committed. No check of Boost.Test here, it is not for two threads.
        auto db = Database::open(path, {.create = false, .read_only = true});
        auto const rows = db ? db->scalar_int64("SELECT count(*) FROM t WHERE v = 42").value_or(std::nullopt).value_or(-1) : -1;
        seen.set_value({rows, result.ticket});
    }));
    auto future = seen.get_future();
    BOOST_REQUIRE(future.wait_for(5s) == std::future_status::ready);
    auto const [rows, got] = future.get();
    BOOST_TEST(rows == 1);
    BOOST_TEST(got == ticket);
    BOOST_TEST(writer->committed() >= ticket);
    BOOST_TEST((std::chrono::steady_clock::now() - start >= 150ms)); // waited for its batch window
}

BOOST_AUTO_TEST_CASE(an_urgent_job_does_not_wait_for_the_window)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.batch_window = 5000ms});
    Results results;
    auto job = insert_job(1, 1, results.collector());
    job.urgent = true;
    writer->post(std::move(job));
    BOOST_TEST(results.wait_for(1, 2000ms));
}

BOOST_AUTO_TEST_CASE(callbacks_run_on_the_given_executor)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path);
    std::mutex mutex;
    std::vector<cm::move_only_function<void()>> posted;
    Executor executor = [&](cm::move_only_function<void()> call) {
        std::lock_guard const lock{mutex};
        posted.push_back(std::move(call));
    };
    std::atomic<int> ran{0};
    auto job = insert_job(1, 1, [&](JobResult) { ran.fetch_add(1); });
    job.executor = executor;
    writer->post(std::move(job));
    BOOST_REQUIRE(eventually([&] {
        std::lock_guard const lock{mutex};
        return posted.size() == 1;
    }));
    BOOST_TEST(ran.load() == 0); // handed over, not run
    posted.front()();
    BOOST_TEST(ran.load() == 1);
}

BOOST_AUTO_TEST_CASE(a_slow_sync_never_blocks_the_poster)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path);
    auto pool = ReadPool::open(path, {}, writer.get());
    BOOST_REQUIRE_MESSAGE(pool.has_value(), explain(pool));

    vfs::set_faults({.sync_delay = 2000ms}, dir.path());
    Results results;
    auto const start = std::chrono::steady_clock::now();
    std::chrono::steady_clock::duration worst{};
    for (int i = 1; i <= 500; ++i)
    {
        auto const before = std::chrono::steady_clock::now();
        writer->post(insert_job(i, i, results.collector()));
        worst = std::max(worst, std::chrono::steady_clock::now() - before);
        if (i % 50 == 0)
            std::this_thread::sleep_for(20ms); // spread over the first, stuck commit
    }
    BOOST_TEST((worst < 50ms));
    // A read is not held up by the stuck commit either.
    std::promise<std::int64_t> read;
    auto const read_start = std::chrono::steady_clock::now();
    (*pool)->read([](Database& db) { return db.scalar_int64("SELECT count(*) FROM t")->value_or(-1); },
        [&](std::int64_t value) { read.set_value(value); });
    auto read_future = read.get_future();
    BOOST_REQUIRE(read_future.wait_for(1500ms) == std::future_status::ready);
    BOOST_TEST((std::chrono::steady_clock::now() - read_start < 1000ms));
    BOOST_TEST(results.size() == 0U); // nothing acknowledged before its sync
    vfs::clear_faults();
    BOOST_REQUIRE(results.wait_for(500, 20s));
    BOOST_TEST((std::chrono::steady_clock::now() - start >= 2000ms));
    (*pool)->stop();
    writer->stop();
}

BOOST_AUTO_TEST_CASE(a_failing_sync_degrades_then_recovers)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    StateLog log;
    auto writer = open_writer(path, {.retry_interval = 100ms, .on_state = log.callback()});
    Results results;
    writer->post(insert_job(1, 1, results.collector()));
    BOOST_REQUIRE(results.wait_for(1));

    vfs::set_faults({.fail_sync = true}, dir.path());
    writer->post(insert_job(2, 2, results.collector()));
    writer->post(insert_job(3, 3, results.collector()));
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::degraded; }));
    BOOST_TEST((writer->state().reason == DegradedReason::write_error));
    std::this_thread::sleep_for(400ms); // several retries, all failing
    BOOST_TEST(results.size() == 1U);  // nothing acknowledged
    BOOST_TEST(writer->stats().retries > 0U);

    vfs::clear_faults();
    BOOST_REQUIRE(results.wait_for(3, 5s));
    for (auto const& result : results.take())
        BOOST_TEST(result.status.has_value());
    // The state turned healthy before the results of the batch that recovered were handed out.
    BOOST_TEST((writer->state().health == WriterHealth::healthy));
    BOOST_TEST(log.saw(WriterHealth::degraded, DegradedReason::write_error));
    writer->stop();
    BOOST_TEST(count_rows(path) == 3);
}

// A caller told "durable" must not read "degraded" afterwards (a service may refuse work while degraded): the
// writer's state turns healthy, and on_state hears of it, before the results of the batch that recovers go out.
BOOST_AUTO_TEST_CASE(the_state_is_healthy_before_the_results_of_the_recovering_batch)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    std::mutex mutex;
    std::vector<std::string> events; // on_state and the results, in the order the writer thread made them
    std::vector<cm::move_only_function<void()>> calls;
    std::unique_ptr<Writer> writer;
    writer = open_writer(path, {.retry_interval = 50ms, .on_state = [&](WriterState const& state) {
                                    std::lock_guard const lock{mutex};
                                    events.push_back("state " + std::string{to_string(state.health)});
                                }});
    // Where the results go: the state is read on the writer thread, as each result is handed out.
    auto executor = [&](cm::move_only_function<void()> call) {
        auto const health = writer->state().health;
        std::lock_guard const lock{mutex};
        events.push_back("result while " + std::string{to_string(health)});
        calls.push_back(std::move(call));
    };
    vfs::set_faults({.fail_sync = true}, dir.path());
    for (int i = 1; i <= 3; ++i)
    {
        auto job = insert_job(i, i, [](JobResult) {});
        job.executor = executor;
        writer->post(std::move(job));
    }
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::degraded; }));
    std::this_thread::sleep_for(150ms); // retries, all failing
    vfs::clear_faults();
    BOOST_REQUIRE(eventually([&] {
        std::lock_guard const lock{mutex};
        return calls.size() == 3U;
    }));
    writer->stop();
    std::vector<std::string> const expected{"state degraded", "state healthy", "result while healthy",
                                            "result while healthy", "result while healthy", "state stopped"};
    BOOST_TEST(events == expected, boost::test_tools::per_element());
    for (auto& call : calls)
        call();
}

BOOST_AUTO_TEST_CASE(a_full_disk_degrades_then_recovers)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.retry_interval = 100ms});
    Results results;
    vfs::set_faults({.disk_full = true}, dir.path());
    for (int i = 1; i <= 20; ++i)
        writer->post(insert_job(i, i, results.collector()));
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::degraded; }));
    BOOST_TEST((writer->state().reason == DegradedReason::disk_full));
    std::this_thread::sleep_for(300ms);
    BOOST_TEST(results.size() == 0U);
    vfs::clear_faults();
    BOOST_REQUIRE(results.wait_for(20, 5s));
    // The state turned healthy before the results of the batch that recovered were handed out.
    BOOST_TEST((writer->state().health == WriterHealth::healthy));
    writer->stop();
    BOOST_TEST(count_rows(path) == 20);
}

BOOST_AUTO_TEST_CASE(low_disk_space_degrades_until_space_is_back)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    std::atomic<std::uint64_t> free_bytes{std::uint64_t{1} << 40};
    auto writer = open_writer(path, {.min_free_bytes = 1000,
                                        .retry_interval = 50ms,
                                        .disk_check_interval = 20ms,
                                        .free_space = [&](std::filesystem::path const&) {
                                            return std::optional<std::uint64_t>{free_bytes.load()};
                                        }});
    Results results;
    writer->post(insert_job(1, 1, results.collector()));
    BOOST_REQUIRE(results.wait_for(1));
    free_bytes = 10;
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::degraded; }));
    BOOST_TEST((writer->state().reason == DegradedReason::low_disk));
    writer->post(insert_job(2, 2, results.collector()));
    std::this_thread::sleep_for(200ms);
    BOOST_TEST(results.size() == 1U);
    free_bytes = std::uint64_t{1} << 40;
    BOOST_REQUIRE(results.wait_for(2, 5s));
    // The state turned healthy before the results of the batch that recovered were handed out.
    BOOST_TEST((writer->state().health == WriterHealth::healthy));
}

BOOST_AUTO_TEST_CASE(a_lock_held_elsewhere_degrades_without_waiting)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.retry_interval = 50ms});
    auto tool = Database::open(path, {.create = false});
    BOOST_REQUIRE(tool.has_value());
    auto held = tool->begin(); // an offline tool's write transaction
    BOOST_REQUIRE(held.has_value());
    Results results;
    writer->post(insert_job(1, 1, results.collector()));
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::degraded; }));
    BOOST_TEST((writer->state().reason == DegradedReason::locked));
    BOOST_TEST(results.size() == 0U);
    held->rollback();
    BOOST_REQUIRE(results.wait_for(1, 5s));
    // The state turned healthy before the results of the batch that recovered were handed out.
    BOOST_TEST((writer->state().health == WriterHealth::healthy));
}

BOOST_AUTO_TEST_CASE(stopping_degraded_abandons_and_says_so)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.retry_interval = 50ms});
    Results results;
    vfs::set_faults({.fail_write = true}, dir.path());
    writer->post(insert_job(1, 1, results.collector()));
    writer->post(insert_job(2, 2, results.collector()));
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::degraded; }));
    writer->stop();
    BOOST_REQUIRE(results.wait_for(2, 1s));
    for (auto const& result : results.take())
    {
        BOOST_TEST(result.batch == 0U);
        BOOST_TEST(!result.status.has_value());
    }
    BOOST_TEST(writer->stats().abandoned_jobs == 2U);
    vfs::clear_faults();
    // After stop, a job is refused at once.
    Results late;
    writer->post(insert_job(3, 3, late.collector()));
    BOOST_REQUIRE(late.wait_for(1, 1s));
    BOOST_TEST(!late.take().front().status.has_value());
    BOOST_TEST(count_rows(path) == 0);
}

// A slow disk and a bounded queue: the writer turns degraded (queue_full) as soon as post() reaches the bound, refuses
// at once what would pass it (busy, never queued: memory stays bounded), keeps committing, acknowledges only what is
// committed, and is healthy again once the queue is back under half of its bound.
BOOST_AUTO_TEST_CASE(a_full_queue_degrades_refuses_then_recovers)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    StateLog log;
    auto writer = open_writer(path, {.max_queued_jobs = 10, .on_state = log.callback()});
    Results results;
    writer->post(insert_job(1, 1, results.collector()));
    BOOST_REQUIRE(results.wait_for(1));
    BOOST_REQUIRE(results.take().front().status.has_value());

    vfs::set_faults({.sync_delay = 1000ms}, dir.path());
    writer->post(insert_job(2, 2, results.collector()));
    std::this_thread::sleep_for(100ms); // its batch is committing, held by the slow sync
    BOOST_TEST((writer->state().health == WriterHealth::healthy));
    for (int i = 3; i <= 30; ++i)
        writer->post(insert_job(i, i, results.collector()));
    // Jobs 2 to 11 wait: the bound, reached by post() itself (the writer thread is still inside the sync). Jobs 12
    // to 30 are refused at once.
    BOOST_TEST((writer->state().health == WriterHealth::degraded));
    BOOST_TEST((writer->state().reason == DegradedReason::queue_full));
    auto stats = writer->stats();
    BOOST_TEST(stats.waiting_jobs == 10U);
    BOOST_TEST(stats.waiting_bytes == 160U);
    BOOST_TEST(stats.refused_jobs == 19U);
    BOOST_REQUIRE(results.wait_for(19, 5s));
    auto refused = results.take();
    BOOST_REQUIRE(refused.size() == 19U); // nothing acknowledged before its sync
    for (auto const& result : refused)
    {
        BOOST_TEST(result.ticket >= 12U);
        BOOST_TEST(result.batch == 0U);
        BOOST_REQUIRE(!result.status.has_value());
        BOOST_TEST((result.status.error().kind == ErrorKind::busy));
    }

    // The disk is fast again: the waiting jobs commit, the queue drains, the writer is healthy.
    vfs::clear_faults();
    BOOST_REQUIRE(results.wait_for(10, 10s));
    for (auto const& result : results.take())
    {
        BOOST_TEST(result.batch != 0U);
        BOOST_TEST(result.status.has_value());
    }
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::healthy; }));
    BOOST_TEST(log.saw(WriterHealth::degraded, DegradedReason::queue_full)); // told by the writer thread
    BOOST_TEST(log.saw(WriterHealth::healthy, DegradedReason::none));
    stats = writer->stats();
    BOOST_TEST(stats.waiting_jobs == 0U);
    BOOST_TEST(stats.waiting_bytes == 0U);
    // The refused tickets (12 to 30) failed alone: committed() moved past them, nobody waits for them.
    BOOST_TEST(writer->wait_committed(30, 5s));
    BOOST_TEST(writer->committed() == 30U);
    // Accepted again.
    writer->post(insert_job(31, 31, results.collector()));
    BOOST_REQUIRE(results.wait_for(1));
    BOOST_TEST(results.take().front().status.has_value());
    writer->stop();
    BOOST_TEST(count_rows(path) == 12); // 1 to 11, and 31
}

// The bound in bytes (Job::bytes): reached, the writer is degraded and refuses; a job alone is accepted whatever its
// size (and keeps the writer degraded until it is committed).
BOOST_AUTO_TEST_CASE(the_queue_bound_counts_bytes_too)
{
    TempDir dir;
    FaultGuard guard;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.max_queued_bytes = 64});
    Results results;
    vfs::set_faults({.sync_delay = 1000ms}, dir.path());
    writer->post(insert_job(1, 1, results.collector()));
    std::this_thread::sleep_for(100ms);
    for (int i = 2; i <= 4; ++i)
        writer->post(insert_job(i, i, results.collector())); // 4 × 16 bytes: the bound
    BOOST_TEST((writer->state().reason == DegradedReason::queue_full));
    writer->post(insert_job(5, 5, results.collector()));
    BOOST_REQUIRE(results.wait_for(1, 5s));
    BOOST_TEST((results.take().front().status.error().kind == ErrorKind::busy));
    vfs::clear_faults();
    BOOST_REQUIRE(results.wait_for(4, 10s));
    results.take();
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::healthy; }));

    auto big = insert_job(6, 6, results.collector());
    big.bytes = 1000; // above the bound, alone in the queue: accepted
    writer->post(std::move(big));
    BOOST_REQUIRE(results.wait_for(1));
    BOOST_TEST(results.take().front().status.has_value());
    BOOST_REQUIRE(eventually([&] { return writer->state().health == WriterHealth::healthy; }));
    writer->stop();
    BOOST_TEST(count_rows(path) == 5);
}

BOOST_AUTO_TEST_CASE(stop_commits_what_is_queued)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.batch_window = 10000ms});
    Results results;
    for (int i = 1; i <= 100; ++i)
        writer->post(insert_job(i, i, results.collector()));
    writer->stop();
    BOOST_REQUIRE(results.wait_for(100, 1s));
    BOOST_TEST(count_rows(path) == 100);
    BOOST_TEST((writer->state().health == WriterHealth::stopped));
}

BOOST_AUTO_TEST_CASE(checkpoints_keep_the_wal_small)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path, {.batch_window = 1ms, .passive_checkpoint_pages = 20, .truncate_checkpoint_pages = 40});
    Results results;
    std::vector<std::uint8_t> const blob(3000, 1);
    // Many small urgent commits of ~1 page per job: a passive checkpoint every ~20 frames keeps the WAL short.
    for (int i = 1; i <= 400; ++i)
    {
        Job job;
        job.body = [i, blob](Database& db) -> cm::expected<void, Error> {
            auto const done = db.exec("INSERT INTO t (id, v) VALUES (?1, ?2)", i, blob); // t is not STRICT
            if (!done)
                return cm::unexpected(done.error());
            return {};
        };
        job.done = results.collector();
        job.urgent = true;
        writer->post(std::move(job));
        if (i % 10 == 0) // batches of ten jobs at most, however slow the machine: the WAL grows by one between two checkpoints
            BOOST_REQUIRE(results.wait_for(static_cast<std::size_t>(i)));
    }
    auto const stats = writer->stats();
    BOOST_TEST(stats.passive_checkpoints > 0U);
    BOOST_TEST(stats.wal_frames_max < 200);
    writer->stop();
    std::error_code ec;
    BOOST_TEST(std::filesystem::file_size(path.string() + "-wal", ec) == 0U); // truncated at stop
    BOOST_TEST(count_rows(path) == 400);
}

// A measure more than a check: jobs at a steady rate for ~2 s, then the commit statistics in the log
// (--log_level=message). Run with TMPDIR on a real disk to see its sync times (/tmp is often a tmpfs).
BOOST_AUTO_TEST_CASE(commit_statistics_are_reported, * boost::unit_test::label("long"))
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path);
    Results results;
    constexpr int count = 2000; // ~1 000 jobs/s
    for (int i = 1; i <= count; ++i)
    {
        writer->post(insert_job(i, i, results.collector()));
        if (i % 2 == 0)
            std::this_thread::sleep_for(2ms);
    }
    BOOST_REQUIRE(results.wait_for(count, 30s));
    auto const s = writer->stats();
    BOOST_TEST(s.batches > 0U);
    BOOST_TEST(s.syncs > 0U);
    BOOST_TEST_MESSAGE("writer on " << dir.path() << ": " << s.jobs << " jobs, " << s.batches << " commits, "
                                    << s.batch_jobs_mean << " jobs/commit (max " << s.batch_jobs_max << "); commit ms p50 "
                                    << s.commit_ms_p50 << " p99 " << s.commit_ms_p99 << " max " << s.commit_ms_max
                                    << "; sync ms p50 " << s.sync_ms_p50 << " p99 " << s.sync_ms_p99 << " max "
                                    << s.sync_ms_max << "; " << s.syncs << " syncs; WAL " << s.wal_frames_max
                                    << " frames max, " << s.passive_checkpoints << " passive checkpoints");
}

BOOST_AUTO_TEST_CASE(the_writer_connection_is_set_as_asked)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = open_writer(path);
    std::promise<std::array<std::int64_t, 3>> got;
    Job job;
    job.body = [&](Database& db) -> cm::expected<void, Error> {
        got.set_value({db.scalar_int64("PRAGMA synchronous")->value_or(-1),
            db.scalar_int64("PRAGMA wal_autocheckpoint")->value_or(-1), db.scalar_int64("PRAGMA foreign_keys")->value_or(-1)});
        return {};
    };
    writer->post(std::move(job));
    auto future = got.get_future();
    BOOST_REQUIRE(future.wait_for(5s) == std::future_status::ready);
    auto const values = future.get();
    BOOST_TEST(values[0] == 2); // FULL
    BOOST_TEST(values[1] == 0); // automatic checkpoints off
    BOOST_TEST(values[2] == 1);
}

BOOST_AUTO_TEST_SUITE_END()
