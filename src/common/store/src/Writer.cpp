// SPDX-License-Identifier: MIT
#include <cm/store/Writer.h>

#include <cm/store/Connection.h>

#include "Text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <random>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace cm::store
{

namespace
{

using Clock = std::chrono::steady_clock;

double to_ms(Clock::duration d) noexcept
{
    return std::chrono::duration<double, std::milli>(d).count();
}

// A fixed window of the last N samples, for percentiles.
class Window
{
public:
    void add(double value) noexcept
    {
        m_values[m_next] = value;
        m_next = (m_next + 1) % m_values.size();
        m_count = std::min(m_count + 1, m_values.size());
    }

    // p in [0, 1]; 0 without samples.
    [[nodiscard]] double percentile(double p) const
    {
        if (m_count == 0)
            return 0;
        std::vector<double> sorted(m_values.begin(), m_values.begin() + static_cast<std::ptrdiff_t>(m_count));
        std::sort(sorted.begin(), sorted.end());
        auto const index = static_cast<std::size_t>(std::lround(p * static_cast<double>(m_count - 1)));
        return sorted[std::min(index, m_count - 1)];
    }

    [[nodiscard]] double mean() const noexcept
    {
        if (m_count == 0)
            return 0;
        double sum = 0;
        for (std::size_t i = 0; i < m_count; ++i)
            sum += m_values[i];
        return sum / static_cast<double>(m_count);
    }

private:
    std::array<double, 1024> m_values{};
    std::size_t m_next = 0;
    std::size_t m_count = 0;
};

std::optional<std::uint64_t> default_free_space(std::filesystem::path const& file)
{
    std::error_code ec;
    auto dir = file.parent_path();
    if (dir.empty())
        dir = ".";
    auto const info = std::filesystem::space(dir, ec);
    if (ec)
        return std::nullopt;
    return static_cast<std::uint64_t>(info.available);
}

DegradedReason reason_of(Engine engine, Error const& error) noexcept
{
    if (error.kind == ErrorKind::busy)
        return DegradedReason::locked;
    if (is_disk_full(engine, error))
        return DegradedReason::disk_full;
    return DegradedReason::write_error;
}

// The disk's errors, not the job's: they fail the whole batch.
bool is_fatal(Error const& error) noexcept
{
    return error.kind == ErrorKind::io || error.kind == ErrorKind::busy;
}

} // namespace

std::string_view to_string(WriterHealth health) noexcept
{
    switch (health)
    {
    case WriterHealth::healthy:
        return "healthy";
    case WriterHealth::degraded:
        return "degraded";
    case WriterHealth::stopped:
        return "stopped";
    }
    return "unknown";
}

std::string_view to_string(DegradedReason reason) noexcept
{
    switch (reason)
    {
    case DegradedReason::none:
        return "none";
    case DegradedReason::write_error:
        return "write error";
    case DegradedReason::disk_full:
        return "disk full";
    case DegradedReason::low_disk:
        return "low disk space";
    case DegradedReason::locked:
        return "locked by another connection";
    case DegradedReason::queue_full:
        return "queue full";
    }
    return "unknown";
}

struct Writer::Impl
{
    struct Entry
    {
        Ticket ticket = 0;
        Job job;
        Clock::time_point posted;
        std::optional<Error> failure; // the body's own error, in the current attempt
    };

    Impl(Writer& writer, Database database, WriterOptions opts)
        : owner(writer), options(std::move(opts)), db(std::move(database))
    {
        if (!options.free_space)
            options.free_space = default_free_space;
    }

    Writer& owner;
    WriterOptions options;
    Database db;
    JournalWatch journal_watch{&Impl::on_journal_frames, this};
    std::optional<Transaction> transaction; // of the open batch

    // Shared with posters.
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::deque<Entry> queue;
    Ticket last_ticket = 0;
    bool stopping = false;
    bool stopped = false;
    std::vector<std::function<void(Ticket)>> listeners;
    // The queue's bound: jobs posted and not yet finished (committed, failed alone or abandoned), and their bytes.
    std::size_t waiting_jobs = 0;
    std::size_t waiting_bytes = 0;
    std::uint64_t refused_jobs = 0;
    bool backlog = false;             // the bound was reached: degraded (queue_full) until the queue is under half
    bool backlog_unannounced = false; // post() changed the state: on_state is owed, from the writer thread

    mutable std::mutex committed_mutex;
    mutable std::condition_variable committed_cv;

    // Completion thread.
    std::mutex done_mutex;
    std::condition_variable done_cv;
    std::deque<cm::move_only_function<void()>> done_queue;
    bool done_stop = false;

    std::thread thread;
    std::thread done_thread;

    // Writer thread only.
    DegradedReason disk_reason = DegradedReason::none; // the disk failed: no commit until a retry succeeds
    std::deque<Entry> pending; // taken from the queue, waiting for a batch
    std::vector<Entry> batch;  // applied in the open transaction
    bool in_tx = false;
    bool unsure = false; // the answer to the COMMIT of `batch` was lost
    std::int64_t mark = 0; // of the last batch begun (servers)
    std::mt19937_64 marks{(std::uint64_t{std::random_device{}()} << 32U) ^ std::random_device{}()};
    std::size_t batch_bytes = 0;
    bool batch_urgent = false;
    Clock::time_point batch_oldest;
    Clock::time_point next_retry;
    Clock::time_point next_disk_check;
    std::atomic<int> wal_frames{0};

    // State and stats, read by other threads.
    mutable std::mutex stats_mutex;
    WriterState state;
    WriterStats counters;
    Window commit_ms;
    Window sync_ms;
    Window batch_jobs;

    // --- Plumbing ---------------------------------------------------------------------------------------------

    // The journal's frames after each commit (store::watch_journal).
    static void on_journal_frames(void* self, int frames)
    {
        auto* impl = static_cast<Impl*>(self);
        impl->wal_frames.store(frames, std::memory_order_relaxed);
        std::lock_guard const lock{impl->stats_mutex};
        impl->counters.wal_frames = frames;
        impl->counters.wal_frames_max = std::max(impl->counters.wal_frames_max, frames);
    }

    [[nodiscard]] bool on_server() const noexcept { return db.engine() != Engine::sqlite; }

    cm::expected<void, Error> prepare()
    {
        watch_journal(db, &journal_watch);
        if (!on_server())
            return {};
        if (auto const made = db.execute_script(
                "CREATE TABLE IF NOT EXISTS cm_writer (id INTEGER NOT NULL PRIMARY KEY, mark BIGINT NOT NULL)");
            !made)
            return made;
        auto const there = db.scalar_int64("SELECT COUNT(*) FROM cm_writer WHERE id = 1");
        if (!there)
            return cm::unexpected(there.error());
        if (there->value_or(0) == 0)
            if (auto const row = db.exec("INSERT INTO cm_writer (id, mark) VALUES (1, 0)");
                !row && row.error().kind != ErrorKind::constraint) // made meanwhile by another program
                return cm::unexpected(row.error());
        return {};
    }

    // Opens the transaction of a batch, with its mark.
    cm::expected<void, Error> begin_batch()
    {
        auto begun = db.begin();
        if (!begun)
            return cm::unexpected(std::move(begun).error());
        transaction.emplace(std::move(*begun));
        if (!on_server())
            return {};
        mark = static_cast<std::int64_t>(marks() >> 1U);
        auto const marked = db.exec("UPDATE cm_writer SET mark = ?1 WHERE id = 1", mark);
        if (!marked)
            return cm::unexpected(marked.error());
        if (*marked != 1)
            return cm::unexpected(Error{ErrorKind::sql, 0, "the row of the table cm_writer is gone"});
        return {};
    }

    void dispatch(Entry& entry, JobResult result) { dispatch(entry.job, std::move(result)); }

    void dispatch(Job& job, JobResult result)
    {
        if (!job.done)
            return;
        cm::move_only_function<void()> call = [done = std::move(job.done), result = std::move(result)]() mutable {
            done(std::move(result));
        };
        if (job.executor)
        {
            job.executor(std::move(call));
            return;
        }
        {
            std::lock_guard const lock{done_mutex};
            done_queue.push_back(std::move(call));
        }
        done_cv.notify_one();
    }

    void run_completions()
    {
        while (true)
        {
            cm::move_only_function<void()> call;
            {
                std::unique_lock lock{done_mutex};
                done_cv.wait(lock, [this] { return done_stop || !done_queue.empty(); });
                if (done_queue.empty())
                    return;
                call = std::move(done_queue.front());
                done_queue.pop_front();
            }
            call();
        }
    }

    // Changes the state (nothing if it is already so); true when it changed, with its copy in `out`.
    bool change_state(WriterHealth health, DegradedReason reason, std::string detail, WriterState& out)
    {
        std::lock_guard const lock{stats_mutex};
        if (state.health == health && state.reason == reason)
            return false;
        state = WriterState{health, reason, std::move(detail), Clock::now()};
        counters.state = state;
        out = state;
        return true;
    }

    void announce(WriterState const& changed) const
    {
        if (options.on_state)
            options.on_state(changed);
    }

    void set_state(WriterHealth health, DegradedReason reason, std::string detail)
    {
        WriterState copy;
        if (change_state(health, reason, std::move(detail), copy))
            announce(copy);
    }

    // The disk failed: no commit until a retry succeeds. Writer thread.
    [[nodiscard]] bool disk_failed() const noexcept { return disk_reason != DegradedReason::none; }

    void enter_degraded(DegradedReason reason, std::string detail)
    {
        disk_reason = reason;
        next_retry = Clock::now() + options.retry_interval;
        set_state(WriterHealth::degraded, reason, std::move(detail));
    }

    // --- The queue's bound (under `mutex`) ----------------------------------------------------------------------

    // Accepting a job of `bytes` would pass the bound (a job alone is accepted whatever its size).
    [[nodiscard]] bool over_bound(std::size_t bytes) const noexcept
    {
        return (options.max_queued_jobs != 0 && waiting_jobs >= options.max_queued_jobs) ||
            (options.max_queued_bytes != 0 && waiting_jobs != 0 && waiting_bytes + bytes > options.max_queued_bytes);
    }

    [[nodiscard]] bool at_bound() const noexcept
    {
        return (options.max_queued_jobs != 0 && waiting_jobs >= options.max_queued_jobs) ||
            (options.max_queued_bytes != 0 && waiting_bytes >= options.max_queued_bytes);
    }

    [[nodiscard]] bool under_half() const noexcept
    {
        return (options.max_queued_jobs == 0 || waiting_jobs <= options.max_queued_jobs / 2) &&
            (options.max_queued_bytes == 0 || waiting_bytes <= options.max_queued_bytes / 2);
    }

    [[nodiscard]] std::string backlog_detail() const
    {
        return detail::concat(std::to_string(waiting_jobs), " jobs (", std::to_string(waiting_bytes),
            " bytes) wait for the disk: the bound is ", std::to_string(options.max_queued_jobs), " jobs, ",
            std::to_string(options.max_queued_bytes), " bytes");
    }

    // From post(), under `mutex`: the bound is reached. Degraded at once, unless the state already says worse (the
    // disk failed, or stopped); the writer thread tells on_state.
    void enter_backlog()
    {
        if (backlog)
            return;
        backlog = true;
        std::lock_guard const lock{stats_mutex};
        if (state.health != WriterHealth::healthy)
            return;
        state = WriterState{WriterHealth::degraded, DegradedReason::queue_full, backlog_detail(), Clock::now()};
        counters.state = state;
        backlog_unannounced = true;
    }

    // Writer thread: the state once the disk is fine (or after a commit): queue_full while the backlog lasts, healthy
    // once the queue is under half of its bound. Under `mutex`, so that post() cannot reach the bound in between.
    void refresh_state()
    {
        WriterState copy;
        bool changed = false;
        {
            std::lock_guard const lock{mutex};
            if (backlog && under_half())
                backlog = false;
            if (!disk_failed())
            {
                changed = backlog ? change_state(WriterHealth::degraded, DegradedReason::queue_full, backlog_detail(), copy)
                                  : change_state(WriterHealth::healthy, DegradedReason::none, {}, copy);
            }
        }
        if (changed)
            announce(copy);
    }

    // Writer thread: tells on_state of a change post() made.
    void announce_backlog()
    {
        {
            std::lock_guard const lock{mutex};
            if (!backlog_unannounced)
                return;
            backlog_unannounced = false;
        }
        announce(state_copy());
    }

    [[nodiscard]] WriterState state_copy() const
    {
        std::lock_guard const lock{stats_mutex};
        return state;
    }

    void finished(std::size_t jobs, std::size_t bytes)
    {
        std::lock_guard const lock{mutex};
        waiting_jobs -= std::min(jobs, waiting_jobs);
        waiting_bytes -= std::min(bytes, waiting_bytes);
    }

    // --- Batches ----------------------------------------------------------------------------------------------

    // The whole batch goes back in front of the pending jobs, in order, to be run again.
    void abort_batch(Error const& error)
    {
        transaction.reset(); // rolled back
        in_tx = false;
        batch_again();
        enter_degraded(reason_of(db.engine(), error), describe(error));
    }

    void batch_again()
    {
        for (auto it = batch.rbegin(); it != batch.rend(); ++it)
        {
            it->failure.reset();
            pending.push_front(std::move(*it));
        }
        if (!batch.empty())
        {
            std::lock_guard const lock{stats_mutex};
            ++counters.retries;
        }
        batch.clear();
        batch_bytes = 0;
        batch_urgent = false;
    }

    // The answer to the COMMIT of `batch` was lost: was it written? False: still not known.
    bool settle()
    {
        // Locks the row of the marks: the lost transaction holds it as long as it is not over.
        auto const found = [&]() -> cm::expected<bool, Error> {
            auto reading = db.begin();
            if (!reading)
                return cm::unexpected(std::move(reading).error());
            auto const last = db.scalar_int64("SELECT mark FROM cm_writer WHERE id = 1 FOR UPDATE");
            if (!last)
                return cm::unexpected(last.error());
            return last->value_or(0) == mark;
        }();
        if (!found)
        {
            enter_degraded(reason_of(db.engine(), found.error()), describe(found.error()));
            return false;
        }
        unsure = false;
        if (!*found)
        {
            batch_again();
            return true;
        }
        {
            std::lock_guard const lock{stats_mutex};
            ++counters.settled;
        }
        return batch_written({}, {});
    }

    // Runs one job in its savepoint. False when the disk failed (the batch is aborted).
    bool apply(Entry& entry)
    {
        if (auto const saved = db.savepoint(); !saved)
        {
            abort_batch(saved.error());
            return false;
        }
        cm::expected<void, Error> outcome = entry.job.body ? entry.job.body(db) : cm::expected<void, Error>{};
        if (!outcome && (is_fatal(outcome.error()) || !db.in_transaction()))
        {
            abort_batch(outcome.error());
            return false;
        }
        if (!outcome)
        {
            entry.failure = outcome.error();
            if (auto const back = db.rollback_to_savepoint(); !back)
            {
                abort_batch(back.error());
                return false;
            }
        }
        if (auto const released = db.release_savepoint(); !released)
        {
            abort_batch(released.error());
            return false;
        }
        return true;
    }

    // Applies the pending jobs, committing whenever the batch is full. False when the disk failed.
    bool apply_pending()
    {
        while (!pending.empty())
        {
            if (!in_tx)
            {
                if (auto const begun = begin_batch(); !begun)
                {
                    transaction.reset();
                    enter_degraded(reason_of(db.engine(), begun.error()), describe(begun.error()));
                    return false;
                }
                in_tx = true;
                batch_oldest = pending.front().posted;
            }
            if (!apply(pending.front()))
                return false;
            auto& entry = pending.front();
            batch_bytes += entry.job.bytes;
            batch_urgent = batch_urgent || entry.job.urgent;
            batch.push_back(std::move(entry));
            pending.pop_front();
            if (batch_bytes >= options.batch_bytes && !commit())
                return false;
        }
        return true;
    }

    // Commits the open batch, then hands out its results. False when the disk failed.
    bool commit()
    {
        auto const before = sync_stats(db);
        auto const start = Clock::now();
        auto const committed = transaction->commit(); // NOLINT(bugprone-unchecked-optional-access): a batch is open
        transaction.reset();
        in_tx = false;
        if (!committed && on_server() && committed.error().kind == ErrorKind::io)
        {
            unsure = true;
            enter_degraded(reason_of(db.engine(), committed.error()), describe(committed.error()));
            return false;
        }
        if (!committed)
        {
            abort_batch(committed.error());
            return false;
        }
        auto const took = Clock::now() - start;
        auto after = sync_stats(db);
        after.syncs -= before.syncs;
        after.sync_ns -= before.sync_ns;
        return batch_written(took, after);
    }

    // `batch` is durable: hands out its results. False when the checkpoint after it failed.
    bool batch_written(std::optional<Clock::duration> took, SyncStats const& synced)
    {
        // The disk took a commit: a degraded writer recovers with this batch. Its state turns healthy (or queue_full
        // while a backlog lasts) before anybody hears of the batch: a caller told "durable" never reads "degraded".
        disk_reason = DegradedReason::none;

        auto last = batch.back().ticket;
        {
            // The tickets post() refused (queue full) between this batch and the next job waiting are done too: they
            // failed alone, at once. committed() moves past them, so that nobody waits for them.
            std::lock_guard const lock{mutex};
            auto const next = !pending.empty() ? pending.front().ticket
                : !queue.empty()               ? queue.front().ticket
                                               : last_ticket + 1;
            last = std::max(last, next - 1);
        }
        std::uint64_t batch_number = 0;
        std::uint64_t failed = 0;
        for (auto const& entry : batch)
            failed += entry.failure ? 1 : 0;
        {
            std::lock_guard const lock{stats_mutex};
            batch_number = ++counters.batches;
            counters.jobs += batch.size();
            counters.failed_jobs += failed;
            // A batch that changed nothing asks nothing of the disk: its time would hide that of the others.
            bool const is_empty = synced.measured && synced.syncs == 0;
            if (took && !is_empty)
                commit_ms.add(to_ms(*took));
            batch_jobs.add(static_cast<double>(batch.size()));
            counters.batch_jobs_max = std::max(counters.batch_jobs_max, static_cast<std::uint32_t>(batch.size()));
            if (synced.measured && !is_empty)
            {
                sync_ms.add(static_cast<double>(synced.sync_ns) / 1e6);
                counters.syncs += synced.syncs;
            }
        }
        std::size_t bytes = 0;
        for (auto const& entry : batch)
            bytes += entry.job.bytes;
        finished(batch.size(), bytes);
        // First the state (healthy after a recovery, or the queue back under half of its bound), told to on_state;
        // then the tickets, the listeners and the results.
        refresh_state();
        {
            std::lock_guard const lock{committed_mutex};
            owner.m_committed.store(last, std::memory_order_release);
        }
        committed_cv.notify_all();
        std::vector<std::function<void(Ticket)>> to_call;
        {
            std::lock_guard const lock{mutex};
            to_call = listeners;
        }
        for (auto const& listener : to_call)
            listener(last);
        for (auto& entry : batch)
        {
            JobResult result{entry.ticket, batch_number, {}};
            if (entry.failure)
                result.status = cm::unexpected(std::move(*entry.failure));
            dispatch(entry, std::move(result));
        }
        batch.clear();
        batch_bytes = 0;
        batch_urgent = false;
        return checkpoint_after_commit();
    }

    // --- Checkpoints and disk space -----------------------------------------------------------------------------

    // One checkpoint (store::checkpoint); false (and degraded) on an I/O error. A busy checkpoint (a reader) is
    // not an error.
    bool checkpoint(CheckpointMode mode, int* log_out = nullptr)
    {
        if (on_server())
            return true;
        auto const start = Clock::now();
        auto const result = store::checkpoint(db, mode);
        auto const ms = to_ms(Clock::now() - start);
        {
            std::lock_guard const lock{stats_mutex};
            counters.checkpoint_ms_last = ms;
            counters.checkpoint_ms_max = std::max(counters.checkpoint_ms_max, ms);
            if (mode == CheckpointMode::truncate)
                ++counters.truncate_checkpoints;
            else
                ++counters.passive_checkpoints;
        }
        if (!result)
        {
            enter_degraded(reason_of(db.engine(), result.error()), describe(result.error()));
            return false;
        }
        if (mode == CheckpointMode::truncate && !result->busy)
            wal_frames.store(0, std::memory_order_relaxed);
        if (log_out != nullptr)
            *log_out = result->log_frames;
        return true;
    }

    bool checkpoint_after_commit()
    {
        auto const frames = wal_frames.load(std::memory_order_relaxed);
        if (options.passive_checkpoint_pages == 0 || frames < static_cast<int>(options.passive_checkpoint_pages))
            return true;
        int log = 0;
        if (!checkpoint(CheckpointMode::passive, &log))
            return false;
        if (options.truncate_checkpoint_pages > 0 && log >= static_cast<int>(options.truncate_checkpoint_pages) &&
            owner.m_active_readers.load(std::memory_order_acquire) == 0)
            return checkpoint(CheckpointMode::truncate);
        return true;
    }

    void update_wal_size()
    {
        auto const size = journal_bytes(owner.m_place);
        std::lock_guard const lock{stats_mutex};
        counters.wal_bytes = size.value_or(0);
    }

    // False when the free space is under the minimum (and the writer degraded).
    bool disk_space_ok()
    {
        auto const* const path = std::get_if<std::filesystem::path>(&owner.m_place);
        if (path == nullptr)
            return true;
        auto const free = options.free_space(*path);
        if (!free || *free >= options.min_free_bytes)
            return true;
        enter_degraded(DegradedReason::low_disk,
            detail::concat(std::to_string(*free), " bytes free, under the minimum of ",
                std::to_string(options.min_free_bytes)));
        return false;
    }

    // A degraded writer's attempt: space, the batch again, a pending checkpoint. A batch that commits ends the
    // degraded state at once (commit()); without one, healthy again once all succeed.
    void try_recovery()
    {
        if (!disk_space_ok())
            return;
        if (unsure && !settle())
            return;
        if (!apply_pending())
            return;
        if (in_tx && !commit())
            return;
        if (!checkpoint_after_commit())
            return;
        disk_reason = DegradedReason::none;
        refresh_state(); // healthy, or queue_full while the backlog lasts
    }

    void abandon_all()
    {
        // Those of a batch whose answer was lost, and could not be asked for again.
        for (auto& entry : batch)
            dispatch(entry, JobResult{entry.ticket, 0, cm::unexpected(Error{ErrorKind::io, 0,
                "the connection was lost during the commit: it may be written, or not"})});
        {
            std::size_t bytes = 0;
            for (auto const& entry : batch)
                bytes += entry.job.bytes;
            finished(batch.size(), bytes);
            std::lock_guard const lock{stats_mutex};
            counters.abandoned_jobs += batch.size();
        }
        batch.clear();
        {
            std::lock_guard const lock{mutex};
            while (!queue.empty())
            {
                pending.push_back(std::move(queue.front()));
                queue.pop_front();
            }
        }
        std::string reason;
        {
            std::lock_guard const lock{stats_mutex};
            reason = detail::concat("not committed: the writer stopped while degraded (", to_string(state.reason), ": ",
                state.detail, ")");
            counters.abandoned_jobs += pending.size();
        }
        std::size_t bytes = 0;
        for (auto& entry : pending)
        {
            bytes += entry.job.bytes;
            dispatch(entry, JobResult{entry.ticket, 0, cm::unexpected(Error{ErrorKind::io, 0, reason})});
        }
        finished(pending.size(), bytes);
        pending.clear();
    }

    // --- The thread -------------------------------------------------------------------------------------------

    void run()
    {
        next_disk_check = Clock::now();
        while (true)
        {
            bool stop = false;
            {
                std::unique_lock lock{mutex};
                auto deadline = Clock::time_point::max();
                if (disk_failed())
                    deadline = next_retry;
                else
                {
                    if (in_tx)
                        deadline = batch_oldest + options.batch_window;
                    deadline = std::min(deadline, next_disk_check);
                }
                wake.wait_until(lock, deadline, [this] { return stopping || !queue.empty() || backlog_unannounced; });
                while (!queue.empty())
                {
                    pending.push_back(std::move(queue.front()));
                    queue.pop_front();
                }
                stop = stopping;
            }
            {
                std::lock_guard const lock{stats_mutex};
                counters.queued = pending.size();
            }
            announce_backlog();
            auto const now = Clock::now();

            if (disk_failed())
            {
                if (now >= next_retry || stop)
                    try_recovery();
                if (disk_failed())
                {
                    if (stop)
                    {
                        abandon_all();
                        break;
                    }
                    continue;
                }
            }

            if (!in_tx && now >= next_disk_check)
            {
                next_disk_check = now + options.disk_check_interval;
                update_wal_size();
                if (!disk_space_ok())
                    continue;
            }

            if (!apply_pending())
                continue;
            if (in_tx && (stop || batch_urgent || Clock::now() >= batch_oldest + options.batch_window))
            {
                if (!commit())
                    continue;
            }
            if (stop && !in_tx)
            {
                std::lock_guard const lock{mutex};
                if (queue.empty() && pending.empty())
                    break;
            }
        }
        if (!disk_failed() && owner.m_active_readers.load(std::memory_order_acquire) == 0)
            (void)checkpoint(CheckpointMode::truncate);
        update_wal_size();
        {
            std::lock_guard const lock{mutex};
            stopped = true;
        }
        set_state(WriterHealth::stopped, DegradedReason::none, {});
        committed_cv.notify_all();
        std::vector<std::function<void(Ticket)>> to_call;
        {
            std::lock_guard const lock{mutex};
            to_call = listeners;
        }
        for (auto const& listener : to_call)
            listener(owner.m_committed.load());
    }
};

Writer::Writer(Place place, std::unique_ptr<Impl> impl) : m_place(std::move(place)), m_impl(std::move(impl))
{
}

cm::expected<std::unique_ptr<Writer>, Error> Writer::open(Place const& place, WriterOptions options)
{
    // The writer's role: durable commits, automatic checkpoints off, and it never waits for a lock: an offline tool
    // holding it makes the writer degraded (and retrying) instead of stalling its thread.
    ConnectionOptions connection;
    connection.role = ConnectionRole::writer;
    connection.cache_kib = options.cache_kib;
    connection.measure = options.measure;
    auto db = connect(place, connection);
    if (!db)
        return cm::unexpected(std::move(db).error());

    std::unique_ptr<Writer> writer{new Writer(place, nullptr)};
    writer->m_impl = std::make_unique<Impl>(*writer, std::move(*db), std::move(options));
    if (auto const prepared = writer->m_impl->prepare(); !prepared)
        return cm::unexpected(prepared.error());
    auto* impl = writer->m_impl.get();
    impl->thread = std::thread{[impl] { impl->run(); }};
    impl->done_thread = std::thread{[impl] { impl->run_completions(); }};
    return writer;
}

Writer::~Writer()
{
    stop();
}

Ticket Writer::post(Job job)
{
    auto& impl = *m_impl;
    Ticket ticket = 0;
    std::string refusal;
    {
        std::lock_guard const lock{impl.mutex};
        ticket = ++impl.last_ticket;
        if (!impl.stopping)
        {
            if (impl.over_bound(job.bytes))
            {
                // The queue is at its bound (a slow disk): refused, so that memory stays bounded.
                ++impl.refused_jobs;
                refusal = detail::concat("not queued: the writer's queue is full (", impl.backlog_detail(), ")");
                {
                    std::lock_guard const stats_lock{impl.stats_mutex};
                    impl.counters.posted = ticket;
                }
                impl.enter_backlog();
                impl.wake.notify_one();
            }
            else
            {
                ++impl.waiting_jobs;
                impl.waiting_bytes += job.bytes;
                impl.queue.push_back(Impl::Entry{ticket, std::move(job), Clock::now(), std::nullopt});
                {
                    std::lock_guard const stats_lock{impl.stats_mutex};
                    impl.counters.posted = ticket;
                }
                if (impl.at_bound())
                    impl.enter_backlog();
                impl.wake.notify_one();
                return ticket;
            }
        }
    }
    if (!refusal.empty())
    {
        // Never inline: on the job's executor, or the completion thread (running while the writer is not stopped).
        impl.dispatch(job, JobResult{ticket, 0, cm::unexpected(Error{ErrorKind::busy, 0, std::move(refusal)})});
        return ticket;
    }
    // Stopped: refused, answered at once.
    if (job.done)
    {
        JobResult result{ticket, 0, cm::unexpected(Error{ErrorKind::io, 0, "not committed: the writer is stopped"})};
        if (job.executor)
            job.executor([done = std::move(job.done), result = std::move(result)]() mutable { done(std::move(result)); });
        else
            job.done(std::move(result));
    }
    return ticket;
}

void Writer::stop()
{
    if (!m_impl)
        return;
    auto& impl = *m_impl;
    {
        std::lock_guard const lock{impl.mutex};
        impl.stopping = true;
    }
    impl.wake.notify_one();
    if (impl.thread.joinable())
        impl.thread.join();
    {
        std::lock_guard const lock{impl.done_mutex};
        impl.done_stop = true;
    }
    impl.done_cv.notify_one();
    if (impl.done_thread.joinable())
        impl.done_thread.join();
}

bool Writer::wait_committed(Ticket ticket, std::chrono::milliseconds timeout) const
{
    auto& impl = *m_impl;
    std::unique_lock lock{impl.committed_mutex};
    return impl.committed_cv.wait_for(lock, timeout, [&] {
        if (m_committed.load(std::memory_order_acquire) >= ticket)
            return true;
        std::lock_guard const queue_lock{impl.mutex};
        return impl.stopped;
    }) && m_committed.load(std::memory_order_acquire) >= ticket;
}

WriterStats Writer::stats() const
{
    auto& impl = *m_impl;
    std::size_t waiting_jobs = 0;
    std::size_t waiting_bytes = 0;
    std::uint64_t refused = 0;
    {
        std::lock_guard const lock{impl.mutex};
        waiting_jobs = impl.waiting_jobs;
        waiting_bytes = impl.waiting_bytes;
        refused = impl.refused_jobs;
    }
    std::lock_guard const lock{impl.stats_mutex};
    WriterStats out = impl.counters;
    out.waiting_jobs = waiting_jobs;
    out.waiting_bytes = waiting_bytes;
    out.refused_jobs = refused;
    out.committed = m_committed.load(std::memory_order_acquire);
    out.batch_jobs_mean = impl.batch_jobs.mean();
    out.commit_ms_p50 = impl.commit_ms.percentile(0.50);
    out.commit_ms_p99 = impl.commit_ms.percentile(0.99);
    out.commit_ms_max = impl.commit_ms.percentile(1.0);
    out.sync_ms_p50 = impl.sync_ms.percentile(0.50);
    out.sync_ms_p99 = impl.sync_ms.percentile(0.99);
    out.sync_ms_max = impl.sync_ms.percentile(1.0);
    return out;
}

WriterState Writer::state() const
{
    auto& impl = *m_impl;
    std::lock_guard const lock{impl.stats_mutex};
    return impl.state;
}

void Writer::on_commit(std::function<void(Ticket)> listener)
{
    auto& impl = *m_impl;
    std::lock_guard const lock{impl.mutex};
    impl.listeners.push_back(std::move(listener));
}

} // namespace cm::store
