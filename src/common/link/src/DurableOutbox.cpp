// SPDX-License-Identifier: MIT
#include <cm/link/DurableOutbox.h>

#include <cm/link/Limits.h>

#include <boost/asio/post.hpp>

#include <algorithm>

namespace cm::link
{

namespace asio = boost::asio;

namespace
{

constexpr std::size_t ack_samples = 1024;

DurableOutbox::Options sane(DurableOutbox::Options options)
{
    options.window = std::max<std::size_t>(options.window, 1);
    options.retry_delay = std::max(options.retry_delay, std::chrono::milliseconds{1});
    options.resend_after = std::max(options.resend_after, std::chrono::milliseconds{1});
    options.resend_most = std::max(options.resend_most, options.resend_after);
    return options;
}

template <class C, class V>
bool contains(const C& container, const V& value)
{
    return std::ranges::find(container, value) != container.end();
}

} // namespace

std::shared_ptr<DurableOutbox> DurableOutbox::create(const asio::any_io_executor& executor, Options options)
{
    return std::shared_ptr<DurableOutbox>(new DurableOutbox(executor, options));
}

DurableOutbox::DurableOutbox(const asio::any_io_executor& executor, Options options)
    : m_strand(asio::make_strand(executor)), m_retry(m_strand), m_options(sane(options))
{
    m_ack_ms.reserve(ack_samples);
}

DurableOutbox::~DurableOutbox() = default;

void DurableOutbox::run(Deferred& later)
{
    for (auto& call : later)
        call();
    later.clear();
}

void DurableOutbox::on_full_state(FullStateHandler handler)
{
    std::lock_guard lock{m_mutex};
    m_on_full_state = std::move(handler);
}

void DurableOutbox::on_dropped(DroppedHandler handler)
{
    std::lock_guard lock{m_mutex};
    m_on_dropped = std::move(handler);
}

// ---- The link ----

void DurableOutbox::bind(const std::shared_ptr<Connection>& connection)
{
    std::weak_ptr<DurableOutbox> weak = weak_from_this();
    connection->on<msg::DurableAck>([weak](msg::DurableAck const& ack) {
        if (auto self = weak.lock())
            self->acknowledge(ack);
    });
    connection->on<msg::WriteRefused>([weak](msg::WriteRefused const& refusal) {
        if (auto self = weak.lock())
            self->refused(refusal);
    });
    connection->on_writable([weak](Priority priority) {
        if (auto self = weak.lock())
            self->writable(priority);
    });
    attach(connection);
}

void DurableOutbox::attach(const std::shared_ptr<Connection>& connection)
{
    std::lock_guard lock{m_mutex};
    m_connection = connection;
    m_paused = true;
    m_blocked = {};
    // Whatever left on the previous link and was not acked goes again, in order: the receiver acks a duplicate
    // without applying it. A request's earlier attempt is forgotten (its late outcome is ignored).
    for (auto& entry : m_entries)
        entry.sent = false;
    m_in_flight = 0;
    for (auto& [entity, state] : m_entities)
    {
        state.resend_at.reset();
        state.resend_delay = m_options.resend_after;
    }
}

void DurableOutbox::resume()
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        m_paused = false;
        pump(later);
    }
    run(later);
}

void DurableOutbox::detach()
{
    std::lock_guard lock{m_mutex};
    m_connection.reset();
    for (auto& entry : m_entries)
        entry.sent = false;
    m_in_flight = 0;
    for (auto& [entity, state] : m_entities)
    {
        state.resend_at.reset();
        state.resend_delay = m_options.resend_after;
    }
    // Nothing to send again until the next link: whoever stops does not wait for it.
    m_retry_at.reset();
    asio::post(m_strand, [weak = weak_from_this()] {
        if (auto const self = weak.lock())
            self->m_retry.cancel();
    });
}

void DurableOutbox::writable(Priority priority)
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        m_blocked[index(priority)] = false;
        pump(later);
    }
    run(later);
}

// ---- Acknowledgements and refusals ----

namespace
{

template <class Entry>
auto* part_of(Entry& entry, Entity entity)
{
    for (auto& part : entry.parts)
        if (part.entity == entity)
            return &part;
    return static_cast<decltype(&entry.parts.front())>(nullptr);
}

} // namespace

void DurableOutbox::ack_part(EntryIt it, Entity entity, Deferred&, std::vector<EntryIt>& done)
{
    auto* part = part_of(*it, entity);
    if (part == nullptr || part->acked)
        return;
    part->acked = true;
    if (--it->remaining == 0 && !it->request)
        done.push_back(it);
}

void DurableOutbox::acknowledge(const msg::DurableAck& ack)
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        std::vector<EntryIt> done;
        std::vector<Entity> touched;
        for (auto const& item : ack.entries)
        {
            auto const found = m_entities.find(item.character);
            if (found == m_entities.end())
            {
                ++m_stats.stale_acks;
                continue;
            }
            auto& state = found->second;
            bool any = false;
            for (auto const it : state.entries)
            {
                auto const* part = part_of(*it, item.character);
                if (part == nullptr || part->acked || part->epoch != item.epoch || part->seq > item.seq)
                    continue;
                ack_part(it, item.character, later, done);
                any = true;
            }
            if (state.epoch == item.epoch)
                state.last_acked = std::max(state.last_acked, item.seq);
            if (any) // it is heard: what is left has its whole time again
            {
                state.resend_delay = m_options.resend_after;
                bool const waiting = std::ranges::any_of(state.entries, [&](EntryIt it) {
                    auto const* part = part_of(*it, item.character);
                    return it->sent && !it->request && part != nullptr && !part->acked;
                });
                state.resend_at = waiting ? std::optional{Clock::now() + state.resend_delay} : std::nullopt;
            }
            else
                ++m_stats.stale_acks;
            touched.push_back(item.character);
        }
        auto const now = Clock::now();
        for (auto const it : done)
        {
            ++m_stats.acked;
            if (it->ever_sent)
            {
                auto const ms = std::chrono::duration<double, std::milli>(now - it->first_sent).count();
                if (m_ack_ms.size() < ack_samples)
                    m_ack_ms.push_back(ms);
                else
                    m_ack_ms[m_ack_next++ % ack_samples] = ms;
            }
            erase_entry(it, later);
        }
        for (auto const entity : touched)
            forget_if_idle(entity);
        pump(later);
        check_empty(later);
    }
    run(later);
}

void DurableOutbox::refused(const msg::WriteRefused& refusal)
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        Asked asked;
        refuse(refusal, asked, later);
        pump(later);
        check_empty(later);
    }
    run(later);
}

void DurableOutbox::refuse(const msg::WriteRefused& refusal, Asked& asked, Deferred& later)
{
    auto const entity = refusal.character;
    auto const found = m_entities.find(entity);
    if (found == m_entities.end() || found->second.epoch != refusal.epoch || found->second.lost)
    {
        ++m_stats.ignored_refusals;
        return;
    }
    auto& state = found->second;
    auto const entries = state.entries; // copied: entries are erased below
    if (refusal.reason == WriteRefusal::gap)
    {
        if (refusal.seq < state.resync_from)
        {
            ++m_stats.ignored_refusals; // about an entry already dropped for an earlier gap
            return;
        }
        ++m_stats.gaps;
        // The entity waits for its full state from now on: erasing what is acked or dropped below never makes it
        // leave (a released entity would otherwise, and its full state start again at seq 1).
        state.full_wanted = true;
        state.last_acked = std::max(state.last_acked, refusal.last_applied);
        // What the receiver applied is durable: acked. What follows it is replaced by a full state.
        std::vector<EntryIt> done;
        for (auto const it : entries)
        {
            auto const* part = part_of(*it, entity);
            if (part != nullptr && part->epoch == refusal.epoch && !part->acked && part->seq <= refusal.last_applied)
                ack_part(it, entity, later, done);
        }
        for (auto const it : done)
        {
            ++m_stats.acked;
            erase_entry(it, later);
        }
        resync(entity, refusal.epoch, refusal.last_applied + 1, asked, later);
    }
    else
    {
        // Definitive: the entity's writes under this epoch are dropped, and the application told.
        if (refusal.reason == WriteRefusal::invalid)
            ++m_stats.invalid;
        else
            ++m_stats.epoch_refusals;
        state.lost = true;
        state.full_wanted = false;
        std::vector<std::uint64_t> ids;
        for (auto const it : entries)
        {
            auto const* part = part_of(*it, entity);
            if (part != nullptr && part->epoch == refusal.epoch && !it->request) // a request gets its reply
                ids.push_back(it->id);
        }
        asked.emplace_back(entity, std::make_shared<Seq>(0));
        for (auto const id : ids)
            if (auto const at = m_by_id.find(id); at != m_by_id.end())
                drop_entry(at->second, entity, asked, later);
        if (m_on_dropped)
            later.push_back([handler = m_on_dropped, entity, epoch = refusal.epoch, reason = refusal.reason,
                             detail = refusal.detail] { handler(entity, epoch, reason, detail); });
    }
    forget_if_idle(entity);
}

void DurableOutbox::request_failed(std::uint64_t id, std::uint64_t attempt, const Error& error)
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        auto const found = m_by_id.find(id);
        if (found == m_by_id.end())
            return;
        auto& entry = *found->second;
        if (entry.attempt != attempt || !entry.sent)
            return; // an earlier attempt: already re-sent (or unsent by a reconnection)
        entry.sent = false;
        --m_in_flight;
        switch (error.code)
        {
        case Errc::would_block: m_blocked[index(entry.priority)] = true; break;
        case Errc::unavailable:
        {
            auto const delay = error.retry_after.count() > 0 ? error.retry_after : m_options.retry_delay;
            entry.not_before = Clock::now() + delay;
            break;
        }
        case Errc::closed:
        case Errc::goodbye:
        case Errc::backlog: m_connection.reset(); break; // the link is gone: the next attach re-sends it
        default: break;                                   // a timeout: at once, same message, same key
        }
        pump(later);
    }
    run(later);
}

void DurableOutbox::request_done(std::uint64_t id, std::uint64_t attempt, const OutboxVerdict& verdict,
                                 const std::function<void()>& deliver)
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        auto const found = m_by_id.find(id);
        if (found == m_by_id.end())
            return;
        auto const it = found->second;
        if (it->attempt != attempt || !it->sent)
            return;
        later.push_back(deliver); // the application hears the reply before what it causes (a full state asked...)
        auto const parts = it->parts;
        if (verdict.kind == OutboxVerdict::Kind::took)
        {
            // The action took its seq in each sequence: acknowledged.
            for (auto& part : it->parts)
            {
                part.acked = true;
                auto const state = m_entities.find(part.entity);
                if (state != m_entities.end() && state->second.epoch == part.epoch)
                    state->second.last_acked = std::max(state->second.last_acked, part.seq);
            }
            ++m_stats.acked;
            erase_entry(it, later);
        }
        else
        {
            // Nothing of it was applied: never acknowledged. Its entities go on as after a refused write: the one the
            // refusal is about as the refusal says, the others (or all, refused before the numbering) with a full
            // state. The entry leaves last, so that an entity released meanwhile stays for its full state.
            ++m_stats.requests_refused;
            Asked asked;
            auto const about = verdict.entity != 0 ? verdict.entity : parts.size() == 1 ? parts.front().entity : 0;
            auto const part = std::ranges::find(parts, about, &Part::entity);
            if (verdict.kind != OutboxVerdict::Kind::refused && part != parts.end())
            {
                bool const gap = verdict.kind == OutboxVerdict::Kind::gap;
                refuse(msg::WriteRefused{about, part->epoch, part->seq, gap ? WriteRefusal::gap : verdict.reason,
                                         gap ? verdict.last_applied : Seq{0}, verdict.detail},
                       asked, later);
                asked.emplace_back(about, std::make_shared<Seq>(0)); // here, or by an earlier gap, its full state is asked for
            }
            for (auto const& other : parts)
                resync(other.entity, other.epoch, other.seq, asked, later);
            if (auto const still = m_by_id.find(id); still != m_by_id.end())
                erase_entry(still->second, later);
        }
        for (auto const& part : parts)
            forget_if_idle(part.entity);
        pump(later);
        check_empty(later);
    }
    run(later);
}

// ---- Entries ----

void DurableOutbox::erase_entry(EntryIt it, Deferred&)
{
    for (auto const& part : it->parts)
    {
        auto const state = m_entities.find(part.entity);
        if (state == m_entities.end())
            continue;
        auto& list = state->second.entries;
        auto const at = std::ranges::find_if(list, [&](EntryIt other) { return other->id == it->id; });
        if (at != list.end())
            list.erase(at);
        // A released or lost entity leaves with its last entry (callers never keep its state across this call), but
        // not while its full state is awaited.
        if (list.empty() && state->second.leaves())
            m_entities.erase(state);
    }
    if (it->sent)
        --m_in_flight;
    m_by_id.erase(it->id);
    m_entries.erase(it);
}

void DurableOutbox::drop_entry(EntryIt it, Entity because, Asked& asked, Deferred& later)
{
    auto const parts = it->parts;
    if (it->request && it->cancel)
        later.push_back([cancel = it->cancel] { cancel(Error{Errc::refused, "dropped from the outbox"}); });
    erase_entry(it, later);
    // A group is taken whole: a part of it acked says that the others are too, though their own acks are not here yet.
    if (std::ranges::any_of(parts, &Part::acked))
    {
        for (auto const& part : parts)
            if (auto const state = m_entities.find(part.entity); state != m_entities.end() && state->second.epoch == part.epoch)
                state->second.last_acked = std::max(state->second.last_acked, part.seq);
        return;
    }
    // Otherwise the other entities lose their part of it: resynchronised with a full state, never silently.
    for (auto const& part : parts)
        if (part.entity != because)
            resync(part.entity, part.epoch, part.seq, asked, later);
}

void DurableOutbox::resync(Entity entity, Epoch epoch, Seq from, Asked& asked, Deferred& later)
{
    // Several of its writes may be lost at once, each with another entity: told once, from the first of them.
    auto const before = std::ranges::find(asked, entity, &Asked::value_type::first);
    bool const told = before != asked.end();
    if (told && *before->second <= from)
        return;
    auto const first = told ? before->second : asked.emplace_back(entity, std::make_shared<Seq>(from)).second;
    *first = from;
    auto const state = m_entities.find(entity);
    if (state == m_entities.end() || state->second.lost || state->second.epoch != epoch)
        return;
    state->second.resync_from = state->second.next_seq;
    state->second.full_wanted = true;
    state->second.resend_at.reset();
    std::vector<std::uint64_t> ids;
    for (auto const it : state->second.entries)
    {
        auto const* part = part_of(*it, entity);
        if (part != nullptr && part->epoch == epoch && !part->acked && part->seq >= from && !it->request)
            ids.push_back(it->id);
    }
    if (m_on_full_state && !told)
        later.push_back([handler = m_on_full_state, entity, epoch, first] { handler(entity, epoch, *first); });
    for (auto const id : ids)
        if (auto const found = m_by_id.find(id); found != m_by_id.end())
            drop_entry(found->second, entity, asked, later);
}

void DurableOutbox::forget_if_idle(Entity entity)
{
    auto const state = m_entities.find(entity);
    if (state != m_entities.end() && state->second.entries.empty() && state->second.leaves())
        m_entities.erase(state);
}

void DurableOutbox::check_empty(Deferred& later)
{
    if (!m_entries.empty() || m_when_empty.empty())
        return;
    for (auto& handler : m_when_empty)
        later.push_back(std::move(handler));
    m_when_empty.clear();
}

cm::expected<std::vector<Seq>, Error> DurableOutbox::add(NewEntry entry)
{
    Deferred later;
    std::vector<Seq> seqs;
    {
        std::lock_guard lock{m_mutex};
        // Checked before anything changes.
        for (std::size_t i = 0; i < entry.held.size(); ++i)
        {
            auto const& held = entry.held[i];
            if (held.entity < limits::min_character || held.entity > limits::max_character)
                return cm::unexpected(Error{Errc::invalid_argument, "entity " + std::to_string(held.entity) +
                                                                        " out of range"});
            for (std::size_t j = 0; j < i; ++j)
                if (entry.held[j].entity == held.entity)
                    return cm::unexpected(Error{Errc::invalid_argument, "entity " + std::to_string(held.entity) +
                                                                            " twice in one write"});
            auto const state = m_entities.find(held.entity);
            if (state == m_entities.end())
                continue;
            if (held.epoch < state->second.epoch)
                return cm::unexpected(Error{Errc::invalid_argument,
                                            "entity " + std::to_string(held.entity) + ": epoch " +
                                                std::to_string(held.epoch) + " is older than " +
                                                std::to_string(state->second.epoch)});
            if (held.epoch == state->second.epoch && state->second.lost)
                return cm::unexpected(Error{Errc::refused, "entity " + std::to_string(held.entity) +
                                                               " was dropped under epoch " +
                                                               std::to_string(held.epoch)});
        }

        // Folded into the entity's latest entry while it has never left.
        if (entry.fold && entry.held.size() == 1)
        {
            auto const state = m_entities.find(entry.held.front().entity);
            if (state != m_entities.end() && state->second.epoch == entry.held.front().epoch &&
                !state->second.entries.empty())
            {
                auto const last = state->second.entries.back();
                if (last->foldable && !last->ever_sent && !last->sent && last->opcode == entry.opcode &&
                    last->parts.size() == 1 && last->parts.front().epoch == entry.held.front().epoch)
                {
                    entry.fold(last->message.get());
                    ++m_stats.folded;
                    return std::vector<Seq>{last->parts.front().seq};
                }
            }
        }

        for (auto const& held : entry.held)
        {
            auto [state, created] = m_entities.try_emplace(held.entity);
            if (created || held.epoch > state->second.epoch)
            {
                // A new lease: the numbering starts again (entries of the older epoch stay until acked).
                auto& fresh = state->second;
                fresh.epoch = held.epoch;
                fresh.next_seq = 1;
                fresh.last_sent = 0;
                fresh.last_acked = 0;
                fresh.resync_from = 0;
                fresh.released = false;
                fresh.lost = false;
                fresh.resend_at.reset();
                fresh.resend_delay = m_options.resend_after;
            }
            state->second.full_wanted = false; // the full state asked for (or a write before it) is here
            seqs.push_back(state->second.next_seq++);
        }

        auto const id = m_next_id++;
        auto built = entry.build(seqs, id);
        Entry made;
        made.id = id;
        for (std::size_t i = 0; i < entry.held.size(); ++i)
            made.parts.push_back(Part{entry.held[i].entity, entry.held[i].epoch, seqs[i], false});
        made.remaining = made.parts.size();
        made.opcode = entry.opcode;
        made.priority = entry.priority;
        made.request = entry.request;
        made.foldable = static_cast<bool>(entry.fold);
        made.message = std::move(built.message);
        made.send = std::move(built.send);
        made.cancel = std::move(built.cancel);
        made.created = Clock::now();
        m_entries.push_back(std::move(made));
        auto const it = std::prev(m_entries.end());
        m_by_id.emplace(id, it);
        for (auto const& part : it->parts)
            m_entities[part.entity].entries.push_back(it);
        ++m_stats.written;
        pump(later);
    }
    run(later);
    return seqs;
}

// Sends what may leave, in order: within the window, not blocked by the link, and not behind a request of one of its
// entities that waits for its reply.
void DurableOutbox::pump(Deferred& later)
{
    if (m_paused || m_in_flight >= m_options.window)
        return;
    auto connection = m_connection.lock();
    if (!connection)
        return;
    auto const now = Clock::now();
    std::vector<Entity> held_back;
    std::optional<Clock::time_point> wake;
    auto const hold = [&](const Entry& entry) {
        for (auto const& part : entry.parts)
            if (!contains(held_back, part.entity))
                held_back.push_back(part.entity);
    };
    auto const is_held = [&](const Entry& entry) {
        return std::ranges::any_of(entry.parts, [&](const Part& part) { return contains(held_back, part.entity); });
    };
    for (auto it = m_entries.begin(); it != m_entries.end();)
    {
        auto& entry = *it;
        if (entry.sent)
        {
            if (entry.request)
                hold(entry);
            ++it;
            continue;
        }
        if (is_held(entry))
        {
            hold(entry);
            ++it;
            continue;
        }
        if (entry.not_before && *entry.not_before > now)
        {
            wake = wake ? std::min(*wake, *entry.not_before) : *entry.not_before;
            hold(entry);
            ++it;
            continue;
        }
        if (m_in_flight >= m_options.window || m_blocked[index(entry.priority)])
            break;
        entry.not_before.reset();
        ++entry.attempt;
        auto const sent = entry.send(*connection, entry.attempt);
        if (!sent)
        {
            if (sent.error().code == Errc::would_block)
            {
                m_blocked[index(entry.priority)] = true;
                break;
            }
            if (sent.error().code == Errc::closed)
            {
                m_connection.reset();
                break;
            }
            // It cannot be encoded: the sender's bug. Dropped, and its entities told: definitive.
            ++m_stats.invalid;
            auto const next = std::next(it);
            for (auto const& part : entry.parts)
            {
                auto const state = m_entities.find(part.entity);
                if (state != m_entities.end() && state->second.epoch == part.epoch)
                    state->second.lost = true;
                if (m_on_dropped)
                    later.push_back([handler = m_on_dropped, entity = part.entity, epoch = part.epoch,
                                     detail = "cannot be encoded: " + sent.error().message] {
                        handler(entity, epoch, WriteRefusal::invalid, detail);
                    });
            }
            if (entry.request && entry.cancel)
                later.push_back([cancel = entry.cancel, error = sent.error()] { cancel(error); });
            std::vector<Entity> entities;
            entities.reserve(entry.parts.size());
            for (auto const& part : entry.parts)
                entities.push_back(part.entity);
            erase_entry(it, later);
            for (auto const entity : entities)
                forget_if_idle(entity);
            it = next;
            continue;
        }
        entry.sent = true;
        ++m_in_flight;
        if (entry.ever_sent)
            ++m_stats.resent;
        else
        {
            entry.ever_sent = true;
            entry.first_sent = now;
            ++m_stats.sent;
        }
        for (auto const& part : entry.parts)
        {
            auto const state = m_entities.find(part.entity);
            if (state == m_entities.end())
                continue;
            if (state->second.epoch == part.epoch)
                state->second.last_sent = std::max(state->second.last_sent, part.seq);
            if (!entry.request && !state->second.resend_at) // a request has its own timeout
            {
                state->second.resend_at = now + state->second.resend_delay;
                wake = wake ? std::min(*wake, *state->second.resend_at) : *state->second.resend_at;
            }
        }
        if (entry.request)
            hold(entry);
        ++it;
    }
    if (wake)
        arm_retry(*wake);
    check_empty(later);
}

void DurableOutbox::arm_retry(Clock::time_point at)
{
    if (m_retry_at && *m_retry_at <= at)
        return;
    m_retry_at = at;
    asio::post(m_strand, [weak = weak_from_this(), at] {
        auto self = weak.lock();
        if (!self)
            return;
        self->m_retry.expires_at(at);
        self->m_retry.async_wait([weak](const boost::system::error_code& error) {
            if (error)
                return;
            auto outbox = weak.lock();
            if (!outbox)
                return;
            Deferred later;
            {
                std::lock_guard lock{outbox->m_mutex};
                outbox->m_retry_at.reset();
                auto const next = outbox->resend_unanswered(Clock::now());
                outbox->pump(later);
                if (next)
                    outbox->arm_retry(*next);
            }
            run(later);
        });
    });
}

std::optional<DurableOutbox::Clock::time_point> DurableOutbox::resend_unanswered(Clock::time_point now)
{
    std::optional<Clock::time_point> next;
    if (m_connection.expired() || m_paused)
        return next; // everything goes again with the next link
    for (auto& [entity, state] : m_entities)
    {
        if (!state.resend_at)
            continue;
        if (*state.resend_at > now)
        {
            next = next ? std::min(*next, *state.resend_at) : *state.resend_at;
            continue;
        }
        state.resend_at.reset(); // set again when they leave
        for (auto const it : state.entries)
            if (it->sent && !it->request)
            {
                it->sent = false;
                --m_in_flight;
            }
        state.resend_delay = std::min(state.resend_delay * 2, m_options.resend_most);
    }
    return next;
}

// ---- Entities ----

void DurableOutbox::release(Entity entity)
{
    std::lock_guard lock{m_mutex};
    auto const state = m_entities.find(entity);
    if (state == m_entities.end())
        return;
    state->second.released = true;
    forget_if_idle(entity);
}

void DurableOutbox::drop(Entity entity)
{
    Deferred later;
    {
        std::lock_guard lock{m_mutex};
        auto const state = m_entities.find(entity);
        if (state == m_entities.end())
            return;
        std::vector<std::uint64_t> ids;
        for (auto const it : state->second.entries)
            ids.push_back(it->id);
        Asked asked{{entity, std::make_shared<Seq>(0)}};
        for (auto const id : ids)
            if (auto const found = m_by_id.find(id); found != m_by_id.end())
                drop_entry(found->second, entity, asked, later);
        m_entities.erase(entity);
        pump(later);
        check_empty(later);
    }
    run(later);
}

std::vector<OutboxLease> DurableOutbox::leases() const
{
    std::lock_guard lock{m_mutex};
    std::vector<OutboxLease> out;
    out.reserve(m_entities.size());
    for (auto const& [entity, state] : m_entities)
        if (!state.lost)
            out.push_back(OutboxLease{entity, state.epoch, state.last_sent, state.last_acked});
    std::ranges::sort(out, {}, &OutboxLease::entity);
    return out;
}

std::size_t DurableOutbox::pending(Entity entity) const
{
    std::lock_guard lock{m_mutex};
    auto const state = m_entities.find(entity);
    return state == m_entities.end() ? 0 : state->second.entries.size();
}

bool DurableOutbox::empty() const
{
    std::lock_guard lock{m_mutex};
    return m_entries.empty();
}

void DurableOutbox::when_empty(std::function<void()> handler)
{
    {
        std::lock_guard lock{m_mutex};
        if (!m_entries.empty())
        {
            m_when_empty.push_back(std::move(handler));
            return;
        }
    }
    handler();
}

OutboxStats DurableOutbox::stats() const
{
    std::lock_guard lock{m_mutex};
    auto stats = m_stats;
    stats.entries = m_entries.size();
    stats.in_flight = m_in_flight;
    stats.entities = m_entities.size();
    if (!m_entries.empty())
        stats.oldest = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - m_entries.front().created);
    if (!m_ack_ms.empty())
    {
        auto samples = m_ack_ms;
        std::ranges::sort(samples);
        stats.ack_ms_p50 = samples[samples.size() / 2];
        stats.ack_ms_p99 = samples[std::min(samples.size() - 1, samples.size() * 99 / 100)];
    }
    return stats;
}

} // namespace cm::link
