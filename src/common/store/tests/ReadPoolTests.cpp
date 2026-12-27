// SPDX-License-Identifier: MIT
// The readers: committed data only, the commit barrier, several at once.
#include <boost/test/unit_test.hpp>

#include "WriterHelpers.h"

#include <cm/store/ReadPool.h>
#include <cm/store/Writer.h>

#include <atomic>
#include <future>

using namespace cm::store;
using namespace std::chrono_literals;
using cm::store::test::explain;
using cm::store::test::insert_job;
using cm::store::test::make_table_db;
using cm::store::test::Results;
using cm::store::test::TempDir;

namespace
{

std::int64_t count_of(Database& db, std::int64_t id)
{
    return db.scalar_int64("SELECT count(*) FROM t WHERE id = ?1", id)->value_or(-1);
}

} // namespace

BOOST_AUTO_TEST_SUITE(store_read_pool)

BOOST_AUTO_TEST_CASE(readers_see_committed_data_only)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = Writer::open(path);
    BOOST_REQUIRE_MESSAGE(writer.has_value(), explain(writer));
    auto pool = ReadPool::open(path, {.readers = 2}, writer->get());
    BOOST_REQUIRE_MESSAGE(pool.has_value(), explain(pool));

    // A job that writes row 42, then holds the writer thread inside the transaction until released.
    std::promise<void> written;
    std::promise<void> release;
    auto release_future = release.get_future().share();
    Results results;
    Job job = insert_job(42, 1, results.collector());
    auto body = std::move(job.body);
    job.body = [&, body = std::move(body), release_future](Database& db) mutable {
        auto result = body(db);
        written.set_value();
        release_future.wait();
        return result;
    };
    auto const ticket = (*writer)->post(std::move(job));
    BOOST_REQUIRE(written.get_future().wait_for(5s) == std::future_status::ready);

    std::promise<std::int64_t> before;
    (*pool)->read([](Database& db) { return count_of(db, 42); }, [&](std::int64_t n) { before.set_value(n); });
    auto before_future = before.get_future();
    BOOST_REQUIRE(before_future.wait_for(5s) == std::future_status::ready);
    BOOST_TEST(before_future.get() == 0); // written, not committed: invisible

    // Asked with the job's ticket: runs once it is committed, and sees it.
    std::promise<std::int64_t> after;
    (*pool)->read([](Database& db) { return count_of(db, 42); }, [&](std::int64_t n) { after.set_value(n); }, {},
        ticket);
    auto after_future = after.get_future();
    BOOST_TEST((after_future.wait_for(200ms) == std::future_status::timeout)); // waits for the commit
    release.set_value();
    BOOST_REQUIRE(after_future.wait_for(5s) == std::future_status::ready);
    BOOST_TEST(after_future.get() == 1);
    BOOST_REQUIRE(results.wait_for(1));
    (*pool)->stop();
}

BOOST_AUTO_TEST_CASE(a_waiting_read_does_not_hold_the_others)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto writer = Writer::open(path, {.batch_window = 1000ms});
    BOOST_REQUIRE(writer.has_value());
    auto pool = ReadPool::open(path, {.readers = 1}, writer->get());
    BOOST_REQUIRE(pool.has_value());
    auto const ticket = (*writer)->post(insert_job(7, 7));
    std::promise<std::int64_t> waiting;
    std::promise<std::int64_t> free;
    (*pool)->read([](Database& db) { return count_of(db, 7); }, [&](std::int64_t n) { waiting.set_value(n); }, {},
        ticket);
    (*pool)->read([](Database& db) { return count_of(db, 7); }, [&](std::int64_t n) { free.set_value(n); });
    auto free_future = free.get_future();
    BOOST_REQUIRE(free_future.wait_for(500ms) == std::future_status::ready); // one reader, not held
    BOOST_TEST(free_future.get() == 0);
    auto waiting_future = waiting.get_future();
    BOOST_REQUIRE(waiting_future.wait_for(5s) == std::future_status::ready);
    BOOST_TEST(waiting_future.get() == 1);
}

BOOST_AUTO_TEST_CASE(readers_work_in_parallel)
{
    TempDir dir;
    auto const path = make_table_db(dir);
    auto pool = ReadPool::open(path, {.readers = 4});
    BOOST_REQUIRE(pool.has_value());
    BOOST_TEST((*pool)->readers() == 4U);
    std::atomic<int> inside{0};
    std::atomic<int> most{0};
    std::atomic<int> finished{0};
    for (int i = 0; i < 16; ++i)
    {
        (*pool)->post(ReadJob{[&](Database&) {
            auto const now = inside.fetch_add(1) + 1;
            auto seen = most.load();
            while (now > seen && !most.compare_exchange_weak(seen, now))
            {
            }
            std::this_thread::sleep_for(30ms);
            inside.fetch_sub(1);
            finished.fetch_add(1);
        }});
    }
    (*pool)->stop(); // runs what is queued
    BOOST_TEST(finished.load() == 16);
    BOOST_TEST(most.load() > 1);
}

BOOST_AUTO_TEST_SUITE_END()
