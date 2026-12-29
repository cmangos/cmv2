// SPDX-License-Identifier: MIT
// The writer thread of a service's database: one thread, one connection, every write of the service.
//
// Any thread posts jobs; post() never waits for the disk. The thread runs the jobs in the order they were posted,
// each in its own SAVEPOINT inside the current batch transaction, and commits the batch when its oldest job has
// waited `batch_window` (10 ms), when it holds `batch_bytes` (1 MiB), or at once after an urgent job (economy). When
// COMMIT returns (WAL written and synced: synchronous = FULL), every job of the batch is durable and its `done`
// callback runs, off the writer thread: on the executor the poster gave, or on the writer's completion thread.
//
//     writer->post({
//         .body = [=](cm::store::Database& db) -> cm::expected<void, cm::store::Error> {
//             return db.exec("UPDATE character_progress SET money = ? WHERE character_id = ?", money, id)
//                 .transform([](int) {});
//         },
//         .done = [=](cm::store::JobResult result) { reply(result.status ? ok : refused); },
//         .executor = logic_executor,
//     });
//
// A job that fails (its body returns an error) is rolled back alone: the rest of its batch is kept, and its
// callback gets the error once the batch is committed. Errors that are the disk's, not the job's (I/O error, disk
// full, a lock held by another program), roll back the whole batch instead; the writer then turns **degraded**:
// it stops committing, acknowledges nothing, reports the state, retries every `retry_interval`, and leaves the
// degraded state when a retry commits: the state turns healthy (on_state told) before committed() moves and before
// any result of that batch is handed out, so that a caller told "durable" never reads "degraded" after it. The batch
// is then run again, from the first job: **a job's body may run more than once**, and must leave its captured data
// intact. Free disk space under `min_free_bytes` makes the writer
// degraded the same way, until space is back.
//
// The queue is bounded (`max_queued_jobs`, `max_queued_bytes`: the jobs posted and not yet committed, or failed, and
// their Job::bytes), so that a slow disk cannot eat the memory. When it reaches either bound, the writer turns
// degraded (`queue_full`) at once, from post(): it goes on committing (the disk is slow, not failing), acknowledges
// only what is committed, and post() refuses what would pass the bound (the callback gets ErrorKind::busy at once,
// nothing is queued). It is healthy again once the queue is back under half of both bounds. A disk error meanwhile
// takes precedence in the state, as long as it lasts.
//
// Checkpoints run in this thread only, between batches (automatic ones are off): PASSIVE once the WAL holds
// `passive_checkpoint_pages` frames, TRUNCATE when it still holds `truncate_checkpoint_pages` afterwards and no
// reader of the service is inside a read (ReadPool). The writer never waits for a lock (busy timeout 0).
//
// On a server (MySQL, MariaDB, PostgreSQL), the checkpoints and the disk are its own. What is ours there is the answer
// that never comes: the connection is lost while COMMIT runs, and nobody knows whether the batch is written. Running it
// again could write it twice (an object given twice). So each batch leaves its mark in the same transaction (the table
// cm_writer, one row, a number never used before); after such a loss the writer reads the mark, waiting first for the lost
// transaction to end, and runs the batch again only when the mark is not there.
//
// Tickets: post() returns the job's ticket, increasing from 1. committed() is the last ticket whose batch is
// committed: every job up to it is durable (or failed alone, refused by post() included). A reader waits for it
// before reading what a job wrote.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/bytes/Function.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace cm::store
{

using Ticket = std::uint64_t;

// Runs a function somewhere else (an asio strand, an event loop). It must not block, nor run the function inline.
using Executor = std::function<void(cm::move_only_function<void()>)>;

struct JobResult
{
    Ticket ticket = 0;
    std::uint64_t batch = 0; // the commit that made it durable; 0: never committed (the writer stopped before)
    cm::expected<void, Error> status; // the body's error, or the reason it was never committed
};

struct Job
{
    // Runs on the writer thread, inside a SAVEPOINT of the batch transaction. May run again (see the top).
    cm::move_only_function<cm::expected<void, Error>(Database&)> body;
    // Runs once, after the commit (or when the writer gives up on the job at stop). May be empty.
    cm::move_only_function<void(JobResult)> done;
    Executor executor;     // where `done` runs; empty: the writer's completion thread
    std::size_t bytes = 0; // its rough size: counts towards batch_bytes and the queue's bound
    bool urgent = false;   // commit as soon as the jobs queued with it are in
};

enum class WriterHealth : std::uint8_t
{
    healthy,
    degraded,
    stopped,
};

enum class DegradedReason : std::uint8_t
{
    none,
    write_error, // an I/O error on a write, a sync or the commit
    disk_full,   // SQLITE_FULL
    low_disk,    // free space under min_free_bytes
    locked,      // another connection holds the write lock (an offline tool)
    queue_full,  // the jobs waiting reached the queue's bound (a slow disk): new jobs are refused
};

[[nodiscard]] std::string_view to_string(WriterHealth health) noexcept;
[[nodiscard]] std::string_view to_string(DegradedReason reason) noexcept;

struct WriterState
{
    WriterHealth health = WriterHealth::healthy;
    DegradedReason reason = DegradedReason::none;
    std::string detail; // the error, for the logs
    std::chrono::steady_clock::time_point since;
};

struct WriterOptions
{
    std::chrono::milliseconds batch_window{10};
    std::size_t batch_bytes = std::size_t{1} << 20;
    std::uint32_t passive_checkpoint_pages = 1000;  // ~4 MiB of 4 KiB pages
    std::uint32_t truncate_checkpoint_pages = 4096; // ~16 MiB left after a passive checkpoint
    std::uint64_t min_free_bytes = std::uint64_t{64} << 20;
    std::chrono::milliseconds retry_interval{1000};
    std::chrono::milliseconds disk_check_interval{1000};
    // The queue's bound (see the top): jobs, and their Job::bytes, posted and not yet committed. 0: no bound.
    std::size_t max_queued_jobs = std::size_t{1} << 18;
    std::size_t max_queued_bytes = std::size_t{256} << 20;
    std::int64_t cache_kib = std::int64_t{64} * 1024;
    bool measure = true; // open through the store's VFS (Vfs.h): sync times in the stats, faults for tests
    // SQLite: free bytes on the database's disk; empty: std::filesystem::space. Nothing: unknown (not checked). Tests use it.
    std::function<std::optional<std::uint64_t>(std::filesystem::path const&)> free_space{}; // NOLINT(readability-redundant-member-init): GCC wants it
    // Called on the writer thread at every change of state (a change made by post(), the queue's bound reached, is
    // told by the writer thread a moment later): quick, never blocking, never posting.
    std::function<void(WriterState const&)> on_state{}; // NOLINT(readability-redundant-member-init)
};

struct WriterStats
{
    Ticket posted = 0;    // last ticket given
    Ticket committed = 0; // last ticket durable
    std::size_t queued = 0;
    std::size_t waiting_jobs = 0;     // posted, not yet committed (or failed): what the queue's bound counts
    std::uint64_t waiting_bytes = 0;  // their Job::bytes
    std::uint64_t refused_jobs = 0;   // refused by post(): the queue was at its bound
    std::uint64_t batches = 0;
    std::uint64_t jobs = 0;        // committed (applied or failed alone)
    std::uint64_t failed_jobs = 0; // rolled back alone
    std::uint64_t abandoned_jobs = 0;
    std::uint64_t settled = 0; // batches whose answer was lost, found written: not run again (servers)
    std::uint64_t retries = 0; // batches run again after the disk failed them
    // Over the last 1 024 commits; the times, over those that wrote something (told apart with the store's VFS only). 0: none yet.
    double batch_jobs_mean = 0;
    std::uint32_t batch_jobs_max = 0;
    double commit_ms_p50 = 0; // the COMMIT statement: WAL write and sync
    double commit_ms_p99 = 0;
    double commit_ms_max = 0;
    double sync_ms_p50 = 0; // syncs of the WAL and the database during a commit (0 without the store's VFS)
    double sync_ms_p99 = 0;
    double sync_ms_max = 0;
    std::uint64_t syncs = 0; // since the start
    std::uint64_t passive_checkpoints = 0;
    std::uint64_t truncate_checkpoints = 0;
    double checkpoint_ms_last = 0;
    double checkpoint_ms_max = 0;
    int wal_frames = 0; // frames in the WAL after the last commit
    int wal_frames_max = 0;
    std::uint64_t wal_bytes = 0; // size of the WAL file
    WriterState state;
};

class Writer
{
public:
    // Opens the writer's connection (the database must exist: migrate it first) and starts its threads.
    [[nodiscard]] static cm::expected<std::unique_ptr<Writer>, Error> open(
        Place const& place, WriterOptions options = {});

    Writer(Writer const&) = delete;
    Writer& operator=(Writer const&) = delete;
    ~Writer(); // stop()

    // Queues a job; never waits for the disk. Refused (not run, the callback gets ErrorKind::busy at once, on the
    // job's executor or the completion thread) when the queue is at its bound. After stop(): the job is not run, its
    // callback gets an error.
    Ticket post(Job job);

    // Commits what is queued, checkpoints (TRUNCATE if no reader is inside a read), and joins the threads. A degraded
    // writer tries once more; what it cannot commit is abandoned (callbacks with an error, batch 0).
    void stop();

    [[nodiscard]] Ticket committed() const noexcept { return m_committed.load(std::memory_order_acquire); }
    // Waits until `ticket` is committed; false at the timeout or if the writer stopped first.
    bool wait_committed(Ticket ticket, std::chrono::milliseconds timeout) const;

    [[nodiscard]] WriterStats stats() const;
    [[nodiscard]] WriterState state() const;
    [[nodiscard]] Place const& place() const noexcept { return m_place; }

    // Called on the writer thread after each commit with the last committed ticket (ReadPool uses it): quick.
    void on_commit(std::function<void(Ticket)> listener);

    // Readers inside a read transaction (kept by ReadPool): the writer truncates the WAL only when there is none.
    [[nodiscard]] std::atomic<int>& active_readers() noexcept { return m_active_readers; }

private:
    struct Impl;
    Writer(Place place, std::unique_ptr<Impl> impl);

    Place m_place;
    std::unique_ptr<Impl> m_impl;
    std::atomic<Ticket> m_committed{0};
    std::atomic<int> m_active_readers{0};
};

} // namespace cm::store
