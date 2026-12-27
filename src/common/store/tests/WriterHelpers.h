// SPDX-License-Identifier: MIT
// Shared by the writer, reader and crash tests: a database with one table, jobs that write to it, small waits.
#pragma once

#include "TempDir.h"

#include <cm/bytes/Function.h>
#include <cm/store/Database.h>
#include <cm/store/Writer.h>

#include <boost/test/unit_test.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace cm::store::test
{

// A database with `t(id INTEGER PRIMARY KEY, v INTEGER NOT NULL)`, created and closed.
inline std::filesystem::path make_table_db(TempDir const& dir, std::string const& name = "w.db")
{
    auto const path = dir / name;
    auto db = Database::open(path);
    BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
    auto const made = db->execute_script("CREATE TABLE t (id INTEGER PRIMARY KEY, v INTEGER NOT NULL)");
    BOOST_REQUIRE_MESSAGE(made.has_value(), explain(made));
    return path;
}

// A job inserting row `id` with value `v`.
inline Job insert_job(std::int64_t id, std::int64_t v, cm::move_only_function<void(JobResult)> done = {})
{
    Job job;
    job.body = [id, v](Database& db) -> cm::expected<void, Error> {
        auto const done_rows = db.exec("INSERT INTO t (id, v) VALUES (?1, ?2)", id, v);
        if (!done_rows)
            return cm::unexpected(done_rows.error());
        return {};
    };
    job.done = std::move(done);
    job.bytes = 16;
    return job;
}

inline std::int64_t count_rows(std::filesystem::path const& path, std::string const& where = "1")
{
    auto db = Database::open(path, {.create = false, .read_only = true});
    BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
    auto const count = db->scalar_int64("SELECT count(*) FROM t WHERE " + where);
    BOOST_REQUIRE_MESSAGE(count.has_value(), explain(count));
    return count->value_or(-1);
}

// Polls `condition` every 5 ms until it holds or `timeout` passes.
inline bool eventually(std::function<bool()> const& condition,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(10000))
{
    auto const deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (condition())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return condition();
}

// Results collected by done callbacks, from any thread.
class Results
{
public:
    cm::move_only_function<void(JobResult)> collector()
    {
        return [this](JobResult result) {
            std::lock_guard const lock{m_mutex};
            m_results.push_back(std::move(result));
            m_cv.notify_all();
        };
    }

    bool wait_for(std::size_t count, std::chrono::milliseconds timeout = std::chrono::milliseconds(10000))
    {
        std::unique_lock lock{m_mutex};
        return m_cv.wait_for(lock, timeout, [&] { return m_results.size() >= count; });
    }

    std::vector<JobResult> take()
    {
        std::lock_guard const lock{m_mutex};
        return std::move(m_results);
    }

    std::size_t size() const
    {
        std::lock_guard const lock{m_mutex};
        return m_results.size();
    }

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::vector<JobResult> m_results;
};

} // namespace cm::store::test
