// SPDX-License-Identifier: MIT
// Keyed durable writes: a request that changes something carries an
// idempotency key; the client retries it with the same key until a final result; the server keeps each final result
// under (sender, key) for 10 minutes and answers a retry the same way, so a write whose reply was lost is never done
// twice.
//
// Client side (a relay opening a session; any program that writes through a request):
//
//     IdempotencyKeys keys;                                  // one per program: keys never repeat, even across
//     auto const key = keys.next();                          // restarts (see below)
//     call_until_final<msg::SessionOpen>(io.get_executor(),
//         [link] { return link->connection(); },             // the current link (a Reconnector), or null
//         msg::SessionOpen{.key = key, ...},
//         [](cm::expected<msg::SessionOpened, Error> result) { ... },  // a final reply or a final error, once
//         {.attempt_timeout = 2s, .retry_delay = 2s, .deadline = 70s},
//         [](const msg::SessionOpened& reply) { return reply.verdict != Verdict::queued; });  // busy, queued: retry
//
// Server side (the login service, the store), on the logic thread or any other (thread safe):
//
//     KeyedResults<msg::SessionOpen> results;                // one per request type (or per family of keys)
//     link->on<msg::SessionOpen>([&](msg::SessionOpen request, Responder<msg::SessionOpen> reply) {
//         auto const sender = link->peer().id;
//         if (results.begin(sender, request.key, reply) != KeyStart::run)
//             return;                                        // answered from the stored result, or joined the run
//         serve(request, [&, sender, key = request.key](cm::expected<msg::SessionOpened, Error> outcome) {
//             results.finish(sender, key, std::move(outcome));   // after the commit; final unless said otherwise
//         });
//     });
//
// Only final results are stored. A temporary one (a reply the application marks `final = false`: busy, queued; an
// error with Errc::unavailable) is sent to the waiting requesters and forgotten: a retry with the same key runs the
// operation again (the operation itself must then be safe to run again, as the "continue the same operation" rule
// of the contract asks). The results live in memory: a write that must survive a restart of the server stores its
// key and result in its own transaction, and the server restore()s them at start-up.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/DurableOutbox.h>
#include <cm/link/Error.h>
#include <cm/link/Message.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace cm::link
{

// Idempotency keys (u64) for one sender: strictly increasing, and never below the wall clock in µs when they are
// drawn. A program that restarts therefore never reuses a key of its previous run, unless that run drew more than one
// key per µs on average, or the clock went back. Thread safe.
class IdempotencyKeys
{
public:
    IdempotencyKeys() = default;
    [[nodiscard]] std::uint64_t next() noexcept;

private:
    std::atomic<std::uint64_t> m_last{0};
};

struct RetryOptions
{
    std::chrono::milliseconds attempt_timeout{0}; // one attempt's timeout; 0: the link's default
    std::chrono::milliseconds retry_delay{1'000}; // before trying again (at least the server's `unavailable` delay)
    std::chrono::milliseconds deadline{0};        // give up after this long (Errc::timeout: outcome unknown); 0: never
};

namespace detail
{

template <Request T>
class KeyedCall : public std::enable_shared_from_this<KeyedCall<T>>
{
public:
    using Reply = typename T::Reply;
    using Handler = std::function<void(cm::expected<Reply, Error>)>;
    using Link = std::function<std::shared_ptr<Connection>()>;
    using Final = std::function<bool(const Reply&)>;

    KeyedCall(const boost::asio::any_io_executor& executor, Link link, T message, Handler handler,
              RetryOptions options, Final is_final)
        : m_timer(executor), m_link(std::move(link)), m_message(std::move(message)), m_handler(std::move(handler)),
          m_options(options), m_is_final(std::move(is_final)), m_started(std::chrono::steady_clock::now())
    {
    }

    void attempt()
    {
        auto connection = m_link ? m_link() : nullptr;
        if (!connection || !connection->is_open())
            return retry({});
        connection->request(
            m_message,
            [self = this->shared_from_this()](cm::expected<Reply, Error> result) {
                if (!result && is_temporary(result.error().code))
                    return self->retry(result.error().retry_after);
                if (result && self->m_is_final && !self->m_is_final(*result))
                    return self->retry({});
                self->m_handler(std::move(result));
            },
            m_options.attempt_timeout);
    }

private:
    void retry(std::chrono::milliseconds asked)
    {
        auto const delay = std::max(asked, m_options.retry_delay);
        if (m_options.deadline.count() > 0 &&
            std::chrono::steady_clock::now() + delay > m_started + m_options.deadline)
            return m_handler(
                cm::unexpected(Error{Errc::timeout, "no final answer before the deadline: outcome unknown"}));
        m_timer.expires_after(delay);
        m_timer.async_wait([self = this->shared_from_this()](const boost::system::error_code& error) {
            if (!error)
                self->attempt();
        });
    }

    boost::asio::steady_timer m_timer;
    Link m_link;
    T m_message;
    Handler m_handler;
    RetryOptions m_options;
    Final m_is_final;
    std::chrono::steady_clock::time_point m_started;
};

} // namespace detail

// Sends `message` (which carries its idempotency key) on link(), again and again with the same content, until a final
// answer: a reply (that `is_final` accepts, when given) or a final error (anything is_temporary() refuses). A timeout,
// a cut, a full queue, `unavailable`: retried after `retry_delay` (or the server's delay), on whatever link() gives
// then. `handler` runs once, on the strand of the connection that answered (or the executor, for the deadline).
template <Request T>
void call_until_final(const boost::asio::any_io_executor& executor, std::function<std::shared_ptr<Connection>()> link,
                      T message, std::function<void(cm::expected<typename T::Reply, Error>)> handler,
                      RetryOptions options = {}, std::function<bool(const typename T::Reply&)> is_final = {})
{
    auto call = std::make_shared<detail::KeyedCall<T>>(executor, std::move(link), std::move(message),
                                                       std::move(handler), options, std::move(is_final));
    boost::asio::post(executor, [call] { call->attempt(); });
}

enum class KeyStart : std::uint8_t
{
    run,      // a new key: serve it, then finish()
    joined,   // the same key is being served: this requester gets its outcome too
    answered, // a final result was stored: answered at once, the same way
};

struct KeyedStats
{
    std::size_t stored = 0;  // final results kept
    std::size_t running = 0; // keys being served
    std::uint64_t runs = 0;
    std::uint64_t answered = 0; // retries answered from a stored result
    std::uint64_t joined = 0;   // retries that joined a run
    std::uint64_t evicted = 0;  // results dropped before their time (max_results)
};

// The final results of one kind of keyed request, per (sender, key), kept `keep` (10 min). Thread safe; requesters
// are answered outside the lock.
template <Request T, std::totally_ordered Key = std::uint64_t>
class KeyedResults
{
public:
    using Reply = typename T::Reply;
    using Result = cm::expected<Reply, Error>;
    using Clock = std::chrono::steady_clock;

    struct Options
    {
        std::chrono::milliseconds keep{600'000};
        std::size_t max_results = 1'000'000; // beyond, the oldest results go first (counted)
        std::function<Clock::time_point()> now = &Clock::now;
    };

    KeyedResults() : KeyedResults(Options{}) {}
    explicit KeyedResults(Options options) : m_options(std::move(options)) {}

    // A keyed request from `sender` (its link identity: Connection::peer().id).
    KeyStart begin(std::uint64_t sender, const Key& key, Responder<T> responder)
    {
        std::optional<Result> stored;
        {
            std::lock_guard lock{m_mutex};
            expire();
            auto const found = m_slots.find({sender, key});
            if (found == m_slots.end())
            {
                Slot slot;
                slot.waiting.push_back(std::move(responder));
                m_slots.emplace(std::pair{sender, key}, std::move(slot));
                ++m_stats.runs;
                return KeyStart::run;
            }
            if (!found->second.done)
            {
                found->second.waiting.push_back(std::move(responder));
                ++m_stats.joined;
                return KeyStart::joined;
            }
            stored = found->second.result;
            ++m_stats.answered;
        }
        answer(responder, *stored);
        return KeyStart::answered;
    }

    // The outcome of a run: answers every requester waiting on the key. Stored for `keep` when `final` (a final
    // reply, or a final error); never when the error is temporary (is_temporary: unavailable...).
    void finish(std::uint64_t sender, const Key& key, Result result, bool final = true)
    {
        std::vector<Responder<T>> waiting;
        {
            std::lock_guard lock{m_mutex};
            auto const found = m_slots.find({sender, key});
            if (found == m_slots.end() || found->second.done)
                return;
            waiting = std::move(found->second.waiting);
            if (final && (result || !is_temporary(result.error().code)))
            {
                found->second.done = true;
                found->second.result = result;
                found->second.waiting.clear();
                m_expiry.push_back({m_options.now() + m_options.keep, {sender, key}});
                ++m_stored;
                evict();
            }
            else
                m_slots.erase(found);
        }
        for (auto const& responder : waiting)
            answer(responder, result);
    }

    // A final result kept on disk by the application (its own transaction), put back at start-up. `age`: how long
    // ago it was decided (it is kept `keep` from then).
    void restore(std::uint64_t sender, const Key& key, Result result, std::chrono::milliseconds age = {})
    {
        std::lock_guard lock{m_mutex};
        Slot slot;
        slot.done = true;
        slot.result = std::move(result);
        if (m_slots.try_emplace(std::pair{sender, key}, std::move(slot)).second)
        {
            m_expiry.push_back({m_options.now() + m_options.keep - age, {sender, key}});
            ++m_stored;
        }
        evict();
    }

    // The stored final result, if any.
    [[nodiscard]] std::optional<Result> find(std::uint64_t sender, const Key& key)
    {
        std::lock_guard lock{m_mutex};
        expire();
        auto const found = m_slots.find({sender, key});
        if (found == m_slots.end() || !found->second.done)
            return std::nullopt;
        return found->second.result;
    }

    [[nodiscard]] KeyedStats stats() const
    {
        std::lock_guard lock{m_mutex};
        auto stats = m_stats;
        stats.stored = m_stored;
        stats.running = m_slots.size() - m_stored;
        return stats;
    }

private:
    struct Slot
    {
        bool done = false;
        Result result = cm::unexpected(Error{Errc::internal, "not finished"});
        std::vector<Responder<T>> waiting;
    };

    static void answer(const Responder<T>& responder, const Result& result)
    {
        if (result)
            (void)responder.reply(*result);
        else
            responder.fail(result.error().code, result.error().message, result.error().retry_after);
    }

    void expire()
    {
        auto const now = m_options.now();
        while (!m_expiry.empty() && m_expiry.front().first <= now)
        {
            drop_stored(m_expiry.front().second);
            m_expiry.pop_front();
        }
    }

    void evict()
    {
        while (m_stored > m_options.max_results && !m_expiry.empty())
        {
            drop_stored(m_expiry.front().second);
            m_expiry.pop_front();
            ++m_stats.evicted;
        }
    }

    void drop_stored(const std::pair<std::uint64_t, Key>& id)
    {
        auto const found = m_slots.find(id);
        if (found != m_slots.end() && found->second.done)
        {
            m_slots.erase(found);
            --m_stored;
        }
    }

    Options m_options;
    mutable std::mutex m_mutex;
    std::map<std::pair<std::uint64_t, Key>, Slot> m_slots;
    std::deque<std::pair<Clock::time_point, std::pair<std::uint64_t, Key>>> m_expiry; // in the order stored
    std::size_t m_stored = 0;
    KeyedStats m_stats;
};

} // namespace cm::link
