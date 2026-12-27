// SPDX-License-Identifier: MIT
// Read-only connections of a service, one thread each: cold loads, administration searches, bursts.
//
// Each job runs in a short read transaction (one snapshot for all its statements) on one of the pool's threads, and
// hands its result to a callback, on the executor the poster gave (or on the reader's thread). A job can ask to run
// only once the writer has committed a ticket (`after`): it then sees everything that ticket's job wrote. A job
// waiting for its ticket never holds a reader: the others run meanwhile.
//
//     pool->read<Image>(
//         [guid](cm::store::Database& db) { return load_image(db, guid); },
//         [reply](Image image) { reply(std::move(image)); },
//         logic_executor, /*after*/ last_ticket_of(guid));
//
// Readers never write; the writer checkpoints around them (it truncates the WAL only when none is inside a read).
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/bytes/Function.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Writer.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <utility>

namespace cm::store
{

struct ReadPoolOptions
{
    std::size_t readers = 2;
    std::int64_t cache_kib = std::int64_t{16} * 1024; // per connection
    std::chrono::milliseconds busy_timeout{1000}; // SQLite only, as the two others
    char const* vfs = nullptr; // SQLite only: a registered VFS (Vfs.h); nullptr: the default one
};

struct ReadJob
{
    cm::move_only_function<void(Database&)> body; // inside a read transaction, on a reader thread
    Ticket after = 0;                               // run once the writer has committed this ticket
};

class ReadPool
{
public:
    // Opens `options.readers` read-only connections and their threads. `writer` (may be null) gives the commit
    // barrier and the count of active readers; it must outlive the pool.
    [[nodiscard]] static cm::expected<std::unique_ptr<ReadPool>, Error> open(
        Place const& place, ReadPoolOptions const& options = {}, Writer* writer = nullptr);

    ReadPool(ReadPool const&) = delete;
    ReadPool& operator=(ReadPool const&) = delete;
    ~ReadPool(); // stop()

    void post(ReadJob job);

    // Runs `body` (Database& → T) on a reader, then `done(T)` on `executor` (empty: on the reader thread).
    template <class Body, class Done>
    void read(Body body, Done done, Executor executor = {}, Ticket after = 0);

    // Runs what is queued (ignoring tickets the writer will never commit), then joins the threads.
    void stop();

    [[nodiscard]] std::size_t readers() const noexcept;
    [[nodiscard]] std::size_t queued() const;

private:
    struct Impl;
    explicit ReadPool(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

template <class Body, class Done>
void ReadPool::read(Body body, Done done, Executor executor, Ticket after)
{
    post(ReadJob{
        [body = std::move(body), done = std::move(done), executor = std::move(executor)](Database& db) mutable {
            auto result = body(db);
            if (executor)
                executor([done = std::move(done), result = std::move(result)]() mutable { done(std::move(result)); });
            else
                done(std::move(result));
        },
        after});
}

} // namespace cm::store
