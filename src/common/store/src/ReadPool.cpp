// SPDX-License-Identifier: MIT
#include <cm/store/ReadPool.h>

#include <cm/store/Connection.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace cm::store
{

namespace
{

// What the readers and the writer's commit listener share: it outlives the pool if the writer keeps the listener.
struct Shared
{
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<ReadJob> queue;
    bool stopping = false;
    bool writer_stopped = false;
};

} // namespace

struct ReadPool::Impl
{
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    Writer* writer = nullptr;
    std::vector<std::thread> threads;

    // Under shared->mutex.
    std::deque<ReadJob>::iterator next_ready()
    {
        auto& queue = shared->queue;
        if (writer == nullptr || shared->stopping || shared->writer_stopped)
            return queue.begin();
        auto const committed = writer->committed();
        return std::find_if(queue.begin(), queue.end(), [&](ReadJob const& job) { return job.after <= committed; });
    }

    void run(Database db)
    {
        while (true)
        {
            ReadJob job;
            {
                std::unique_lock lock{shared->mutex};
                shared->cv.wait(lock, [&] {
                    return next_ready() != shared->queue.end() || (shared->stopping && shared->queue.empty());
                });
                auto const it = next_ready();
                if (it == shared->queue.end())
                    return;
                job = std::move(*it);
                shared->queue.erase(it);
            }
            if (writer != nullptr)
                writer->active_readers().fetch_add(1, std::memory_order_acq_rel);
            {
                // One image for the whole job; when it cannot begin, each statement has its own (still consistent).
                auto reading = db.begin_read();
                if (job.body)
                    job.body(db);
                if (reading)
                    (void)reading->commit();
            }
            if (writer != nullptr)
                writer->active_readers().fetch_sub(1, std::memory_order_acq_rel);
        }
    }
};

ReadPool::ReadPool(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

cm::expected<std::unique_ptr<ReadPool>, Error> ReadPool::open(
    Place const& place, ReadPoolOptions const& options, Writer* writer)
{
    auto impl = std::make_unique<Impl>();
    impl->writer = writer;
    std::vector<Database> connections;
    auto const count = std::max<std::size_t>(options.readers, 1);
    for (std::size_t i = 0; i < count; ++i)
    {
        ConnectionOptions connection;
        connection.role = ConnectionRole::reader;
        connection.lock_wait = options.busy_timeout;
        connection.cache_kib = options.cache_kib;
        connection.vfs = options.vfs;
        auto db = connect(place, connection);
        if (!db)
            return cm::unexpected(std::move(db).error());
        connections.push_back(std::move(*db));
    }
    if (writer != nullptr)
    {
        std::weak_ptr<Shared> weak = impl->shared;
        writer->on_commit([weak, writer](Ticket) {
            auto const shared = weak.lock();
            if (!shared)
                return;
            {
                std::lock_guard const lock{shared->mutex};
                if (writer->state().health == WriterHealth::stopped)
                    shared->writer_stopped = true;
            }
            shared->cv.notify_all();
        });
    }
    std::unique_ptr<ReadPool> pool{new ReadPool(std::move(impl))};
    auto* raw = pool->m_impl.get();
    for (auto& db : connections)
        raw->threads.emplace_back([raw, db = std::move(db)]() mutable { raw->run(std::move(db)); });
    return pool;
}

ReadPool::~ReadPool()
{
    stop();
}

void ReadPool::post(ReadJob job)
{
    auto& shared = *m_impl->shared;
    {
        std::lock_guard const lock{shared.mutex};
        shared.queue.push_back(std::move(job));
    }
    shared.cv.notify_all();
}

void ReadPool::stop()
{
    if (!m_impl)
        return;
    {
        std::lock_guard const lock{m_impl->shared->mutex};
        m_impl->shared->stopping = true;
    }
    m_impl->shared->cv.notify_all();
    for (auto& thread : m_impl->threads)
    {
        if (thread.joinable())
            thread.join();
    }
    m_impl->threads.clear();
}

std::size_t ReadPool::readers() const noexcept
{
    return m_impl->threads.size();
}

std::size_t ReadPool::queued() const
{
    std::lock_guard const lock{m_impl->shared->mutex};
    return m_impl->shared->queue.size();
}

} // namespace cm::store
