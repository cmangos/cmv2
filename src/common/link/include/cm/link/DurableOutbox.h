// SPDX-License-Identifier: MIT
// The sender's side of numbered durable writes: the outbox of a
// map towards the store. It numbers each write (entity, epoch, seq), keeps it in memory until the store's DurableAck
// says it is on disk, and re-sends what was not acked, in order, after every reconnection. It never drops a write
// silently: an entry leaves only with its durable ack, or with a refusal the application is told about.
//
//     auto outbox = DurableOutbox::create(io.get_executor(), {.window = 256});
//     // A gap (WriteRefused{gap}), or a trade lost with another character: write that character's full state.
//     // What it wrote from `from` on never happened; what it wrote before stands, even if it is not acked yet: a trade among them
//     // is undone in the first case only.
//     outbox->on_full_state([&](Entity guid, Epoch epoch, Seq from) { world.post([=] { write_full_state(guid, epoch, from); }); });
//     // A definitive refusal (stale_epoch, not_holder, invalid): drop the character unsaved, disconnect the player.
//     outbox->on_dropped([&](Entity guid, Epoch, WriteRefusal why, const std::string& detail) { ... });
//
//     // Each connection to the store (Reconnector::on_connected), on its strand:
//     outbox->bind(connection);   // takes DurableAck, WriteRefused and on_writable; the outbox is paused
//     connection->request(msg::StoreHello{.leases = outbox->leases(), ...}, [=](auto welcome) {
//         outbox->acknowledge(...);   // first, `last_applied` of each lease kept: what was taken before the cut
//         for (auto const& lease : welcome->leases)
//             if (lease.verdict != keep) outbox->drop(lease.character);   // drop, handed_over
//         outbox->resume();       // re-sends everything not acked, in order, at P1
//     });
//
//     // From any thread (the world thread): a difference. The outbox gives it the next seq of the character...
//     outbox->write<msg::CharacterWrite>(guid, epoch,
//         [&](Seq seq) { return msg::CharacterWrite{.character = guid, .epoch = epoch, .seq = seq, ...}; },
//         // ...or, while the character's latest entry is still unsent (window full, link down), folds the new
//         // changes into it under the same seq instead of queueing another one. Omit it: never folded.
//         [&](msg::CharacterWrite& unsent) { merge_into(unsent.difference, changes); });
//     // A trade between two characters of this map: one message, one transaction, never folded.
//     outbox->write_group<msg::CharacterWrites>({{a, epoch_a}, {b, epoch_b}}, [&](std::span<const Seq> seqs) {...});
//     // A keyed write that takes its place in the characters' sequences (an economy action, a handover): a reply
//     // that took its seqs acknowledges it (outbox_verdict of the reply type, msg/Control.h); a refusal (a gap, a
//     // stale epoch...) does not, and is handled as a refused write. It is re-sent with the same message (same
//     // idempotency key) after a cut or a timeout, and the later writes of its characters wait for its reply.
//     outbox->request<msg::MailSend>({{guid, epoch}}, [&](std::span<const Seq> seqs) {...}, [](auto reply) {...});
//     // After the final write with `release`, or a handover: the character leaves once everything is acked.
//     outbox->release(guid);
//
// Window: at most `window` entries (W, 256) are in flight (sent, not acked); the others wait, unsent, and fold the
// newer writes of their character. Backpressure: a send refused by the link (would_block) waits for on_writable;
// nothing is lost. Order: the entries of one character leave in seq order; across characters, in the order written.
// No answer: the store says nothing to a write it cannot take now (its queue full, its disk failing). While the link stays up,
// the writes of a character that nothing answered go again, in order, with the same seqs, `resend_after` after they left, then
// after twice as long, up to `resend_most`; an ack of the character brings the delay back.
//
// Thread safe. `make` and `fold` run under the outbox's lock: they must not call the outbox. Every other callback
// (on_full_state, on_dropped, a request's reply, when_empty) runs without the lock, on the thread that caused it (the
// connection's strand for acks and replies).
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Durable.h>
#include <cm/link/Error.h>
#include <cm/link/Message.h>
#include <cm/link/msg/Control.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cm::link
{

// A temporary failure of a request: its outcome is unknown or it was not served; send it again, with the same
// idempotency key. Anything else is a final answer.
[[nodiscard]] constexpr bool is_temporary(Errc code) noexcept
{
    switch (code)
    {
    case Errc::timeout:
    case Errc::closed:
    case Errc::would_block:
    case Errc::unavailable:
    case Errc::goodbye:
    case Errc::backlog:
    case Errc::connect_failed:
    case Errc::tls_failed: return true;
    default: return false;
    }
}

// A reply type the outbox can carry (request()): it says what became of the request's seqs.
template <class R>
concept HasOutboxVerdict = requires(const R& reply) {
    { outbox_verdict(reply) } -> std::same_as<OutboxVerdict>;
};

// What the outbox declares for one entity at a resynchronisation (StoreHello: leases held).
struct OutboxLease
{
    Entity entity = 0;
    Epoch epoch = 0;
    Seq last_sent = 0;  // the highest seq sent under this epoch, before or after a cut
    Seq last_acked = 0; // the highest seq acknowledged

    bool operator==(const OutboxLease&) const = default;
};

// The outbox's counters.
struct OutboxStats
{
    std::uint64_t written = 0;      // entries created
    std::uint64_t folded = 0;       // writes folded into an unsent entry
    std::uint64_t sent = 0;         // first sends
    std::uint64_t resent = 0;       // sends after a cut, a timeout or `unavailable`
    std::uint64_t acked = 0;        // entries acknowledged (durable ack, or a request's reply that took its seqs)
    std::uint64_t requests_refused = 0; // requests answered without taking their seqs (gap, dropped, refused)
    std::uint64_t stale_acks = 0;   // ack entries for nothing pending (duplicates, late)
    std::uint64_t gaps = 0;         // gap refusals handled (full states asked)
    std::uint64_t epoch_refusals = 0; // stale_epoch and not_holder
    std::uint64_t invalid = 0;      // invalid refusals, or messages that cannot be encoded
    std::uint64_t ignored_refusals = 0; // refusals about entries already handled
    std::size_t entries = 0;        // waiting, sent or not
    std::size_t in_flight = 0;      // sent, not acked
    std::size_t entities = 0;
    std::optional<std::chrono::milliseconds> oldest; // age of the oldest entry not acked
    double ack_ms_p50 = 0;          // first send → ack, over the last 1 024 acks
    double ack_ms_p99 = 0;
};

struct DurableOutboxOptions
{
    std::size_t window = 256;                     // W: entries in flight
    std::chrono::milliseconds request_timeout{0}; // a request entry's timeout; 0: the link's default
    std::chrono::milliseconds retry_delay{1'000}; // after `unavailable` without a delay of its own
    std::chrono::milliseconds resend_after{5'000}; // a write without an answer, the link up
    std::chrono::milliseconds resend_most{60'000};
};

class DurableOutbox : public std::enable_shared_from_this<DurableOutbox>
{
public:
    using Options = DurableOutboxOptions;

    using FullStateHandler = std::function<void(Entity, Epoch, Seq from)>;
    using DroppedHandler = std::function<void(Entity, Epoch, WriteRefusal, const std::string& detail)>;

    [[nodiscard]] static std::shared_ptr<DurableOutbox> create(const boost::asio::any_io_executor& executor,
                                                               Options options = {});

    DurableOutbox(const DurableOutbox&) = delete;
    DurableOutbox& operator=(const DurableOutbox&) = delete;
    ~DurableOutbox();

    // ---- Handlers: before the first write. ----

    // A gap, or a write about this entity lost with another one's (a group dropped): write its full state. Its writes from `from` on
    // are lost, and only those.
    void on_full_state(FullStateHandler handler);
    // A definitive refusal: the entity's writes under that epoch are dropped.
    void on_dropped(DroppedHandler handler);

    // ---- The link. ----

    // Registers on<DurableAck>, on<WriteRefused> and on_writable on `connection` (call it on the connection's strand,
    // in the connect handler), then attach(connection).
    void bind(const std::shared_ptr<Connection>& connection);
    // Sends through `connection` from now on. Everything sent on a previous connection and not acked is unsent again,
    // to be re-sent in order. Paused: nothing leaves until resume() (after the resynchronisation).
    void attach(const std::shared_ptr<Connection>& connection);
    void resume();
    // The link is gone: nothing leaves until the next attach().
    void detach();

    // What bind() registers, for an application that dispatches these messages itself.
    void acknowledge(const msg::DurableAck& ack);
    void refused(const msg::WriteRefused& refusal);
    void writable(Priority priority);

    // ---- Writing: from any thread. ----

    // A write about one entity: the next seq of `entity` under `epoch` (1 after a new epoch). With `fold`, the write
    // is folded into the entity's latest entry instead, if that entry was written with a fold too, has never been
    // sent, and has the same type and epoch: its seq is returned. Errors: invalid_argument (entity out of range, an
    // epoch older than the entity's current one), refused (the entity was dropped under this epoch).
    template <Notification T>
    cm::expected<Seq, Error> write(Entity entity, Epoch epoch, std::function<T(Seq)> make,
                                   std::function<void(T&)> fold = {});

    // A write about several entities, one message and one transaction: the next seq of each, in order.
    template <Notification T>
    cm::expected<std::vector<Seq>, Error> write_group(std::vector<Held> entities,
                                                      std::function<T(std::span<const Seq>)> make);

    // A keyed request in the entities' sequences (each gets its next seq; `entities` may be empty). A temporary
    // failure (is_temporary, or a reply whose verdict is `retry`) sends the same message again, after a
    // reconnection, a timeout, on_writable, or the delay `unavailable` asked for. The later writes of its entities
    // wait for its final reply, which goes to `on_reply` and whose verdict (outbox_verdict, msg/Control.h) the outbox
    // applies, before the callbacks it causes:
    //   took             acknowledged, in each sequence;
    //   gap              as WriteRefused{gap} for its entity (what it applied is acked, a full state asked), and a
    //                    full state asked for its other entities;
    //   dropped          as WriteRefused{reason} for its entity (on_dropped), a full state for the others;
    //   refused          a full state asked for each of its entities;
    // and a final error (not temporary) as `refused`. Only `took` acknowledges it.
    template <Request T>
    cm::expected<std::vector<Seq>, Error> request(std::vector<Held> entities,
                                                  std::function<T(std::span<const Seq>)> make,
                                                  std::function<void(cm::expected<typename T::Reply, Error>)> on_reply);

    // ---- Entities. ----

    // The entity leaves the outbox once all its entries are acked (after its final write, or a handover). It may be
    // called at once after the final write: if a gap drops that write, the entity stays until its full state (which
    // carries the release again) is written and acked, with the numbering going on.
    void release(Entity entity);
    // Forgets the entity now, with all its entries (StoreWelcome said drop or handed_over). A group that included it
    // is dropped too: its other entities are asked for a full state. A request entry gets Errc::refused.
    void drop(Entity entity);
    // Every entity held, for StoreHello.
    [[nodiscard]] std::vector<OutboxLease> leases() const;
    // Entries of this entity not yet acked.
    [[nodiscard]] std::size_t pending(Entity entity) const;

    // ---- Draining. ----

    [[nodiscard]] bool empty() const;
    // Calls `handler` once the outbox is empty (at once if it is), without the lock.
    void when_empty(std::function<void()> handler);

    [[nodiscard]] OutboxStats stats() const;

private:
    using Clock = std::chrono::steady_clock;
    using SendFn = std::function<cm::expected<void, Error>(Connection&, std::uint64_t attempt)>;
    using CancelFn = std::function<void(Error)>;

    struct Built
    {
        std::shared_ptr<void> message; // the typed message, folded in place
        SendFn send;
        CancelFn cancel; // a request: tells its handler it will never be answered
    };

    struct NewEntry
    {
        std::vector<Held> held;
        std::uint16_t opcode = 0;
        Priority priority = Priority::p1;
        bool request = false;
        std::function<Built(std::span<const Seq> seqs, std::uint64_t id)> build;
        std::function<void(void*)> fold; // not empty: fold into the entity's unsent entry when possible
    };

    struct Part
    {
        Entity entity = 0;
        Epoch epoch = 0;
        Seq seq = 0;
        bool acked = false;
    };

    struct Entry
    {
        std::uint64_t id = 0;
        std::vector<Part> parts;
        std::size_t remaining = 0; // parts not acked
        std::uint16_t opcode = 0;
        Priority priority = Priority::p1;
        bool request = false;
        bool foldable = false;
        bool sent = false;
        bool ever_sent = false;
        std::uint64_t attempt = 0;
        std::shared_ptr<void> message;
        SendFn send;
        CancelFn cancel;
        Clock::time_point created;
        Clock::time_point first_sent;
        std::optional<Clock::time_point> not_before; // a request answered `unavailable`
    };
    using EntryIt = std::list<Entry>::iterator;

    struct EntityState
    {
        Epoch epoch = 0;
        Seq next_seq = 1;
        Seq last_sent = 0;
        Seq last_acked = 0;
        Seq resync_from = 0; // a gap was handled: refusals of a lower seq are about entries already dropped
        bool released = false;
        bool lost = false; // definitively refused under `epoch`
        // A full state was asked (a gap, or a group lost) and not written yet: the entity stays, released or not and
        // even without an entry, so that its full state goes on with its numbering (never seq 1 again: the receiver
        // would ack it as a duplicate without applying it). Cleared by its next write, a new epoch, lost or drop().
        bool full_wanted = false;
        std::deque<EntryIt> entries; // in seq order
        // Its writes that left and that nothing answered: when they go again, and the delay after that.
        std::optional<Clock::time_point> resend_at;
        std::chrono::milliseconds resend_delay{0};

        // Leaves the outbox once it has no entry left.
        [[nodiscard]] bool leaves() const noexcept { return lost || (released && !full_wanted); }
    };

    // Callbacks gathered under the lock, run after it.
    using Deferred = std::vector<std::function<void()>>;
    using Asked = std::vector<std::pair<Entity, std::shared_ptr<Seq>>>;

    DurableOutbox(const boost::asio::any_io_executor& executor, Options options);

    cm::expected<std::vector<Seq>, Error> add(NewEntry entry);
    void pump(Deferred& later);
    void erase_entry(EntryIt it, Deferred& later);
    // Drops an entry; the other entities of a group lose their part of it and are resynchronised. `asked`: the
    // entities already handled by the current operation (each is told once, from its first write that is lost).
    void drop_entry(EntryIt it, Entity because, Asked& asked, Deferred& later);
    // Drops the entity's unacked writes of `epoch` from seq `from` on (they cannot apply: the receiver would see a
    // gap), and asks the application for a full state.
    void resync(Entity entity, Epoch epoch, Seq from, Asked& asked, Deferred& later);
    void ack_part(EntryIt it, Entity entity, Deferred& later, std::vector<EntryIt>& done);
    void forget_if_idle(Entity entity);
    void check_empty(Deferred& later);
    void request_failed(std::uint64_t id, std::uint64_t attempt, const Error& error);
    // The final answer of a request's attempt: `deliver` (the application's reply handler) runs first, then the
    // callbacks the verdict causes. Nothing if the attempt is not the current one.
    void request_done(std::uint64_t id, std::uint64_t attempt, const OutboxVerdict& verdict,
                      const std::function<void()>& deliver);
    // As refused(), under the lock.
    void refuse(const msg::WriteRefused& refusal, Asked& asked, Deferred& later);
    void arm_retry(Clock::time_point at);
    // Makes the writes without an answer for too long go again; when to look next.
    [[nodiscard]] std::optional<Clock::time_point> resend_unanswered(Clock::time_point now);
    static void run(Deferred& later);

    boost::asio::strand<boost::asio::any_io_executor> m_strand;
    boost::asio::steady_timer m_retry;
    Options const m_options;

    mutable std::mutex m_mutex;
    FullStateHandler m_on_full_state;
    DroppedHandler m_on_dropped;
    std::weak_ptr<Connection> m_connection;
    bool m_paused = true;
    std::array<bool, priority_count> m_blocked{};
    std::list<Entry> m_entries; // in the order written
    std::unordered_map<std::uint64_t, EntryIt> m_by_id;
    std::unordered_map<Entity, EntityState> m_entities;
    std::uint64_t m_next_id = 1;
    std::size_t m_in_flight = 0;
    std::optional<Clock::time_point> m_retry_at;
    std::vector<std::function<void()>> m_when_empty;
    OutboxStats m_stats;
    std::vector<double> m_ack_ms; // ring of the last 1 024
    std::size_t m_ack_next = 0;
};

// ---- Templates ----

template <Notification T>
cm::expected<Seq, Error> DurableOutbox::write(Entity entity, Epoch epoch, std::function<T(Seq)> make,
                                              std::function<void(T&)> fold)
{
    static_assert(T::message_class == MessageClass::durable_numbered,
                  "the outbox carries numbered durable writes (class durable_numbered)");
    NewEntry entry;
    entry.held = {Held{entity, epoch}};
    entry.opcode = raw(T::opcode);
    entry.priority = priority_of<T>();
    entry.build = [make = std::move(make)](std::span<const Seq> seqs, std::uint64_t) {
        auto message = std::make_shared<T>(make(seqs.front()));
        SendFn send = [message](Connection& connection, std::uint64_t) { return connection.notify(*message); };
        return Built{message, std::move(send), {}};
    };
    if (fold)
        entry.fold = [fold = std::move(fold)](void* message) { fold(*static_cast<T*>(message)); };
    auto seqs = add(std::move(entry));
    if (!seqs)
        return cm::unexpected(std::move(seqs).error());
    return seqs->front();
}

template <Notification T>
cm::expected<std::vector<Seq>, Error> DurableOutbox::write_group(std::vector<Held> entities,
                                                                 std::function<T(std::span<const Seq>)> make)
{
    static_assert(T::message_class == MessageClass::durable_numbered,
                  "the outbox carries numbered durable writes (class durable_numbered)");
    NewEntry entry;
    entry.held = std::move(entities);
    entry.opcode = raw(T::opcode);
    entry.priority = priority_of<T>();
    entry.build = [make = std::move(make)](std::span<const Seq> seqs, std::uint64_t) {
        auto message = std::make_shared<T>(make(seqs));
        SendFn send = [message](Connection& connection, std::uint64_t) { return connection.notify(*message); };
        return Built{message, std::move(send), {}};
    };
    return add(std::move(entry));
}

template <Request T>
cm::expected<std::vector<Seq>, Error> DurableOutbox::request(
    std::vector<Held> entities, std::function<T(std::span<const Seq>)> make,
    std::function<void(cm::expected<typename T::Reply, Error>)> on_reply)
{
    static_assert(T::message_class == MessageClass::durable_numbered || T::message_class == MessageClass::durable_keyed,
                  "the outbox carries durable writes");
    using Reply = typename T::Reply;
    static_assert(HasOutboxVerdict<Reply>,
                  "a reply the outbox carries says what became of its seqs: OutboxVerdict outbox_verdict(const Reply&)");
    NewEntry entry;
    entry.held = std::move(entities);
    entry.opcode = raw(T::opcode);
    entry.priority = priority_of<T>();
    entry.request = true;
    entry.build = [make = std::move(make), on_reply = std::move(on_reply), weak = weak_from_this(),
                   timeout = m_options.request_timeout](std::span<const Seq> seqs, std::uint64_t id) mutable {
        auto message = std::make_shared<T>(make(seqs));
        auto handler = std::make_shared<std::function<void(cm::expected<Reply, Error>)>>(std::move(on_reply));
        SendFn send = [message, handler, weak, id, timeout](Connection& connection,
                                                            std::uint64_t attempt) -> cm::expected<void, Error> {
            connection.request(
                *message,
                [handler, weak, id, attempt](cm::expected<Reply, Error> reply) {
                    auto self = weak.lock();
                    if (!self)
                        return;
                    if (!reply && is_temporary(reply.error().code))
                        return self->request_failed(id, attempt, reply.error());
                    // A final error: the action did not run (a server that ran it answers its result).
                    auto const verdict = reply ? outbox_verdict(*reply) : OutboxVerdict::refused();
                    if (verdict.kind == OutboxVerdict::Kind::retry)
                        return self->request_failed(id, attempt, Error{Errc::unavailable, "the reply asks to retry", {}});
                    self->request_done(id, attempt, verdict, [&] {
                        if (*handler)
                            (*handler)(std::move(reply));
                    });
                },
                timeout);
            return {};
        };
        CancelFn cancel = [handler](Error error) {
            if (*handler)
                (*handler)(cm::unexpected(std::move(error)));
        };
        return Built{message, std::move(send), std::move(cancel)};
    };
    return add(std::move(entry));
}

} // namespace cm::link
