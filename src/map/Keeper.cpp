// SPDX-License-Identifier: MIT
#include "map/Keeper.h"

#include <cm/link/Tls.h>
#include <cm/link/msg/RowOps.h>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

namespace cm::map
{

namespace asio = boost::asio;
namespace msg = link::msg;
namespace gen = link::msg::gen;
using msg::WorldEnterResult;
using msg::WorldLeftReason;

Keeper::Keeper(asio::io_context& io, cm::log::Log& log, std::string name, KeeperOptions options, Handlers handlers)
    : m_io(io), m_log(log), m_name(std::move(name)), m_options(std::move(options)), m_handlers(std::move(handlers)),
      m_outbox(link::DurableOutbox::create(io.get_executor()))
{
}

cm::expected<std::shared_ptr<Keeper>, std::string> Keeper::open(
    asio::io_context& io, cm::log::Log& log, std::string name, KeeperOptions options, Handlers handlers)
{
    auto key = link::KeyPair::generate();
    if (!key)
        return cm::unexpected("no key: " + key.error().message);
    auto tls = link::make_tls_context(*key);
    if (!tls)
        return cm::unexpected("TLS: " + tls.error().message);
    std::shared_ptr<Keeper> self{new Keeper(io, log, std::move(name), std::move(options), std::move(handlers))};
    self->m_key = key->fingerprint();
    std::weak_ptr<Keeper> const weak = self;
    // The store asks for all of it: what it was sent from `from` on is lost, and a whole one says it again.
    self->m_outbox->on_full_state([weak](link::Entity guid, Epoch epoch, link::Seq from) {
        auto const keeper = weak.lock();
        if (!keeper)
            return;
        auto const at = keeper->m_held.find(static_cast<Guid>(guid));
        if (at == keeper->m_held.end() || at->second.epoch != epoch)
            return;
        if (keeper->shared_since(at->first, epoch, from))
        {
            // As a whole, it would have what another gave it, and that the other still has: what the store has is right for the two.
            keeper->m_log.warning("{}: an exchange of character {} did not reach the store: it is out, as it was before", keeper->m_name, guid);
            return keeper->lose(at->first);
        }
        keeper->m_log.warning("{}: character {} is written again as a whole, the store missed something", keeper->m_name, guid);
        if (at->second.acting)
        {
            at->second.whole_then = true;
            return;
        }
        keeper->take_state(at->first, at->second);
        keeper->write(at->first, at->second, at->second.last.has_value(), true);
    });
    self->m_outbox->on_dropped([weak](link::Entity guid, Epoch, link::WriteRefusal, std::string const& detail) {
        if (auto const keeper = weak.lock())
        {
            keeper->m_log.error("{}: the store refuses what is written of character {}: {}", keeper->m_name, guid, detail);
            keeper->lose(static_cast<Guid>(guid));
        }
    });

    link::Reconnector::Options wanted;
    wanted.client.host = self->m_options.host;
    wanted.client.port = self->m_options.port;
    wanted.client.server_key = self->m_options.centre_key;
    wanted.client.name = "map";
    wanted.client.software = self->m_options.software;
    wanted.client.server_role = link::PeerRole::store;
    wanted.client.role = link::PeerRole::map;
    wanted.client.transport = self->m_options.transport;
    wanted.max_delay = std::chrono::seconds{1}; // the login service tells the store our key at any moment
    self->m_link = link::Reconnector::create(io.get_executor(), std::move(*tls), std::move(wanted));
    self->m_link->on_connected([weak](std::shared_ptr<link::Connection> const& connection) {
        if (auto const keeper = weak.lock(); keeper && !keeper->m_stopped)
            keeper->came(connection);
    });
    self->m_link->on_disconnected([weak](link::Error const& error) {
        auto const keeper = weak.lock();
        if (!keeper || keeper->m_stopped)
            return;
        keeper->m_log.print(keeper->m_held.empty() ? cm::log::Level::info : cm::log::Level::warning,
            "{}: the store is gone: {}. What its {} players do is kept, and written when it is back", keeper->m_name, error.message, keeper->m_held.size());
        keeper->m_outbox->detach();
        keeper->set_ready(false);
    });
    self->m_link->on_failed([weak](link::Error const& error, std::chrono::milliseconds) {
        auto const keeper = weak.lock();
        if (keeper && !keeper->m_stopped && std::exchange(keeper->m_last_error, error.message) != error.message)
            keeper->m_log.print(cm::log::Level::detail, "{}: the store cannot be reached yet: {}", keeper->m_name, error.message);
    });
    self->m_link->start();
    return self;
}

void Keeper::set_ready(bool ready)
{
    if (std::exchange(m_ready, ready) != ready)
        m_handlers.on_ready();
}

void Keeper::stop()
{
    if (std::exchange(m_stopped, true))
        return;
    m_outbox->detach();
    m_link->stop(link::GoodbyeReason::shutdown, "the map stops", std::chrono::seconds{2});
}

// --- The link ---

void Keeper::came(std::shared_ptr<link::Connection> const& connection)
{
    m_last_error.clear();
    m_outbox->bind(connection);
    std::weak_ptr<Keeper> const weak = weak_from_this();
    connection->on<msg::DurableAck>([weak](msg::DurableAck const& ack) {
        if (auto const self = weak.lock())
            self->acknowledged(ack);
    });
    connection->on<msg::ReturnCharacter>([weak, from = std::weak_ptr{connection}](msg::ReturnCharacter const& wanted) {
        auto const self = weak.lock();
        auto const to = from.lock();
        if (self && to && !self->m_stopped)
            self->asked_back(to, wanted);
    });
    connection->on<msg::Notice>([weak, from = std::weak_ptr{connection}](msg::Notice const& notice) {
        auto const self = weak.lock();
        auto const to = from.lock();
        if (self && to && !self->m_stopped)
            self->noticed(to, notice);
    });
    // The store is about to stop: what is played is written, and nobody plays until it is back.
    connection->on_drain([weak, from = std::weak_ptr{connection}](std::string const& /*why*/) {
        auto const self = weak.lock();
        if (!self)
            return;
        std::vector<Guid> all;
        for (auto const& [guid, held] : self->m_held)
            if (held.in_world)
                all.push_back(guid);
        for (auto const guid : all)
            self->m_handlers.wanted(guid, WorldLeftReason::stopping);
        self->drained(from);
    });
    hello(connection);
}

// All is written: even what follows the answer to an action, that is not there yet when the action goes.
void Keeper::drained(std::weak_ptr<link::Connection> const& to)
{
    m_outbox->when_empty([weak = weak_from_this(), to] {
        auto const self = weak.lock();
        auto const connection = to.lock();
        if (!self || !connection)
            return;
        if (!self->m_outbox->empty())
            return self->drained(to);
        connection->goodbye(link::GoodbyeReason::drain, "drained");
    });
}

void Keeper::hello(std::shared_ptr<link::Connection> const& connection)
{
    msg::StoreHello out;
    std::set<Guid> declared;
    for (auto const& lease : m_outbox->leases())
    {
        out.leases.push_back({static_cast<Guid>(lease.entity), lease.epoch, lease.last_sent, lease.last_acked});
        declared.insert(static_cast<Guid>(lease.entity));
    }
    for (auto const& [guid, held] : m_held) // those of which nothing is written yet
        if (!declared.contains(guid))
            out.leases.push_back({guid, held.epoch, 0, 0});
    connection->request(out, [weak = weak_from_this(), from = std::weak_ptr{connection}](cm::expected<msg::StoreWelcome, link::Error> const& welcome) {
        auto const self = weak.lock();
        if (!self || self->m_stopped || !from.lock())
            return;
        if (welcome)
            return self->welcomed(*welcome);
        auto const wait = std::make_shared<asio::steady_timer>(self->m_io, self->m_options.again);
        wait->async_wait([weak, from, wait](boost::system::error_code const&) {
            auto const later = weak.lock();
            auto const again = from.lock();
            if (later && again && !later->m_stopped)
                later->hello(again);
        });
    });
}

void Keeper::welcomed(msg::StoreWelcome const& welcome)
{
    if (m_era != 0 && m_era != welcome.era && !m_held.empty())
        m_log.warning("{}: the store started again: {} characters are not held here any more", m_name, m_held.size());
    m_era = welcome.era;
    // What it has on its disk first, then only what it takes back.
    msg::DurableAck before;
    for (auto const& lease : welcome.leases)
        if (auto const at = m_held.find(lease.character); lease.verdict == msg::LeaseVerdict::keep && at != m_held.end())
            before.entries.push_back({lease.character, at->second.epoch, lease.last_applied});
    acknowledged(before);
    for (auto const& lease : welcome.leases)
        if (lease.verdict != msg::LeaseVerdict::keep)
            lose(lease.character);
    m_outbox->resume();
    m_log.info("{}: connected to the store", m_name);
    set_ready(true);
}

void Keeper::asked_back(std::shared_ptr<link::Connection> const& from, msg::ReturnCharacter const& wanted)
{
    auto const at = m_held.find(wanted.character);
    auto result = link::CommandResult::done;
    if (at == m_held.end())
        result = link::CommandResult::not_loaded;
    else if (at->second.epoch != wanted.epoch)
        result = link::CommandResult::stale;
    else if (!at->second.in_world) // on its way: it will not come
    {
        result = link::CommandResult::not_loaded;
        auto const done = std::move(at->second.done);
        m_held.erase(at);
        done(cm::unexpected(WorldEnterResult::not_given));
    }
    else if (!at->second.last)
        m_handlers.wanted(wanted.character, WorldLeftReason::returned);
    (void)from->notify(msg::CommandAck{.command_id = wanted.command_id, .result = result, .code = 0, .value = 0, .detail = {}});
}

void Keeper::noticed(std::shared_ptr<link::Connection> const& from, msg::Notice const& notice)
{
    auto const at = m_held.find(notice.character);
    auto const result = at == m_held.end() || !at->second.in_world || at->second.last ? link::CommandResult::not_loaded
        : at->second.epoch != notice.epoch                                           ? link::CommandResult::stale
                                                                                     : link::CommandResult::done;
    (void)from->notify(msg::CommandAck{.command_id = notice.command_id, .result = result, .code = 0, .value = 0, .detail = {}});
    if (result == link::CommandResult::done && m_handlers.notice)
        m_handlers.notice(notice.character, notice);
}

// --- A character ---

void Keeper::load(Guid guid, Epoch epoch, Loaded done)
{
    if (m_stopped || !m_ready)
        return done(cm::unexpected(WorldEnterResult::unavailable));
    if (auto const at = m_held.find(guid); at != m_held.end())
    {
        if (at->second.epoch >= epoch)
            return done(cm::unexpected(WorldEnterResult::not_given)); // it is here for another session: it comes back when that one is out
        lose(guid); // it was taken from us meanwhile
    }
    auto& held = m_held[guid];
    held.epoch = epoch;
    held.done = std::move(done);
    ask(guid, epoch);
}

void Keeper::ask(Guid guid, Epoch epoch)
{
    auto const to = m_link->connection();
    auto const answer = [weak = weak_from_this(), guid, epoch](cm::expected<msg::CharacterImageReply, link::Error> const& loaded) {
        auto const self = weak.lock();
        if (!self)
            return;
        auto const at = self->m_held.find(guid);
        if (at == self->m_held.end() || at->second.epoch != epoch || at->second.in_world)
            return; // asked back meanwhile
        auto const done = std::move(at->second.done);
        if (!loaded || loaded->result != msg::LoadResult::ok || !loaded->image.rows.character_place || !loaded->image.rows.character_progress)
        {
            self->m_held.erase(at);
            return done(cm::unexpected(loaded ? WorldEnterResult::not_given : WorldEnterResult::unavailable));
        }
        auto& held = at->second;
        held.rows = held.sent = loaded->image.rows;
        if (!held.rows.character_sheet)
            held.rows.character_sheet.emplace();
        held.in_world = true;
        held.next = std::chrono::steady_clock::now() + self->m_options.every;
        Character character{loaded->image.identity, *held.rows.character_place, *held.rows.character_progress, held.rows};
        if (loaded->image.absence_known)
            character.absent = std::chrono::seconds{loaded->image.absent_s};
        done(std::move(character));
    };
    if (to)
        to->request(msg::LoadCharacter{guid, epoch}, answer);
    else
        asio::post(m_io, [answer] { answer(cm::unexpected(link::Error{link::Errc::closed, "not connected", {}})); });
}

void Keeper::take_state(Guid guid, Held& held) const
{
    if (auto now = m_handlers.state(guid)) // nothing once it is out: its last one stands
    {
        held.rows = std::move(now->rows);
        held.rows.character_place = now->place;
        held.rows.character_progress = now->progress;
    }
}

void Keeper::write(Guid guid, Held& held, bool leaves, bool whole)
{
    auto const put = [](msg::Difference& to, Held const& from) {
        if (to.full_state)
        {
            to.state = from.rows;
            return;
        }
        to.changes = msg::rows::difference(from.before, from.rows);
        to.changes.character_place = {gen::OneOp::put, *from.rows.character_place};
        to.changes.character_progress = {gen::OneOp::put, *from.rows.character_progress};
    };
    std::function<void(msg::CharacterWrite&)> fold; // one that waits still takes the newer values
    if (!leaves && !whole)
        fold = [&](msg::CharacterWrite& unsent) { put(unsent.difference, held); }; // since the same write as before
    auto const seq = m_outbox->write<msg::CharacterWrite>(
        guid, held.epoch,
        [&](link::Seq given) {
            held.before = held.sent;
            msg::CharacterWrite out{guid, held.epoch, given, {}};
            out.difference.full_state = whole;
            out.difference.release = leaves;
            out.difference.logout = leaves;
            out.difference.quit = leaves && held.why == WorldLeftReason::logout;
            put(out.difference, held);
            return out;
        },
        std::move(fold));
    if (!seq)
    {
        m_log.error("{}: character {} cannot be written: {}", m_name, guid, seq.error().message);
        return;
    }
    held.sent = held.rows;
    if (leaves)
    {
        held.last = *seq;
        m_outbox->release(guid);
    }
}

bool Keeper::together(Guid a, Guid b, std::function<bool()> const& change, std::function<void()> kept)
{
    std::array const both{m_held.find(a), m_held.find(b)};
    if (m_stopped || !m_ready || a == b || std::ranges::any_of(both, [&](auto const& one) { return one == m_held.end() || !one->second.in_world || one->second.last || one->second.acting; }))
        return false;
    // The store looks whether they have as much together after as before: nothing else is in the write of the two.
    for (auto const& one : both)
    {
        take_state(one->first, one->second);
        write(one->first, one->second, false, false);
    }
    if (!change())
        return false;
    std::vector<link::Held> who;
    for (auto const& one : both)
    {
        take_state(one->first, one->second);
        who.push_back({one->first, one->second.epoch});
    }
    auto const seqs = m_outbox->write_group<msg::CharacterWrites>(who, [&](std::span<link::Seq const> given) {
        msg::CharacterWrites out;
        for (std::size_t i = 0; i < both.size(); ++i)
        {
            auto& held = both.at(i)->second;
            auto& part = out.writes.emplace_back(msg::WriteEntry{both.at(i)->first, held.epoch, given[i], {}});
            part.difference.changes = msg::rows::difference(held.sent, held.rows);
            part.difference.changes.character_place = {gen::OneOp::put, *held.rows.character_place};
            part.difference.changes.character_progress = {gen::OneOp::put, *held.rows.character_progress};
        }
        // What one has no more because the other has it is not destroyed, nor what hangs on it.
        for (std::size_t i = 0; i < both.size(); ++i)
        {
            auto& its = out.writes.at(i).difference.changes;
            auto const& put = out.writes.at(1 - i).difference.changes.item.put;
            auto const forget = [&](auto& keys) {
                std::erase_if(keys, [&](auto const& key) { return std::ranges::contains(put, key.item_id, &gen::ItemRow::item_id); });
            };
            forget(its.item.deleted);
            forget(its.item_enchantment.replaced);
            forget(its.item_spell_charge.replaced);
            forget(its.item_loot.replaced);
            forget(its.item_gift.deleted);
        }
        return out;
    });
    if (!seqs) // it was changed: what the store has is what they come back with, not from within this call
    {
        m_log.error("{}: an exchange of the characters {} and {} cannot be written: {}", m_name, a, b, seqs.error().message);
        asio::post(m_io, [weak = weak_from_this(), a, b] {
            if (auto const self = weak.lock(); self && !self->m_stopped)
                for (auto const guid : {a, b})
                    self->lose(guid);
        });
        return true;
    }
    for (auto const& one : both)
        one->second.before = std::exchange(one->second.sent, one->second.rows);
    m_exchanges.push_back({{link::Numbered{a, who[0].epoch, seqs->at(0)}, link::Numbered{b, who[1].epoch, seqs->at(1)}}, std::move(kept)});
    return true;
}

// Whether it exchanged something with another in one of its writes from `from` on.
bool Keeper::shared_since(Guid guid, Epoch epoch, link::Seq from) const
{
    return std::ranges::any_of(m_exchanges, [&](Exchange const& one) {
        return std::ranges::any_of(one.parts, [&](link::Numbered const& part) { return part.entity == guid && part.epoch == epoch && part.seq >= from; });
    });
}

// --- What the store alone can do ---

namespace
{

template <class T>
msg::EconomyParty& party_of(T& action)
{
    if constexpr (requires { action.sender; })
        return action.sender;
    else
        return action.receiver;
}

// What the store says it has now.
void take_change(gen::CharacterRows& rows, msg::PartyChange const& change)
{
    if (rows.character_progress)
        rows.character_progress->money = change.money;
    auto const forget = [&](std::int64_t id) {
        auto const its = [id](auto const& row) { return row.item_id == id; };
        std::erase_if(rows.item, its);
        std::erase_if(rows.item_enchantment, its);
        std::erase_if(rows.item_spell_charge, its);
        std::erase_if(rows.item_gift, its);
        std::erase_if(rows.item_loot, its);
    };
    for (auto const id : change.items_removed)
        forget(static_cast<std::int64_t>(id));
    auto const& more = change.items_added;
    for (auto const& row : more.item) // one it had may be there as it is now
        forget(row.item_id);
    std::ranges::copy(more.item, std::back_inserter(rows.item));
    std::ranges::copy(more.item_enchantment, std::back_inserter(rows.item_enchantment));
    std::ranges::copy(more.item_spell_charge, std::back_inserter(rows.item_spell_charge));
    std::ranges::copy(more.item_gift, std::back_inserter(rows.item_gift));
    std::ranges::copy(more.item_loot, std::back_inserter(rows.item_loot));
}

} // namespace

template <class T>
bool Keeper::act_as(Guid guid, T const& action, Acted done)
{
    auto const at = m_held.find(guid);
    if (m_stopped || !m_ready || at == m_held.end() || !at->second.in_world || at->second.last || at->second.acting)
        return false;
    auto& held = at->second;
    take_state(guid, held);
    write(guid, held, false, false);
    auto const seqs = m_outbox->request<T>(
        {{guid, held.epoch}},
        [&](std::span<link::Seq const> given) {
            auto out = action;
            out.key = m_keys.next();
            party_of(out) = {.character = guid, .epoch = held.epoch, .seq = given.front()};
            return out;
        },
        [weak = weak_from_this(), guid, epoch = held.epoch, done = std::move(done)](cm::expected<msg::EconomyReply, link::Error> const& reply) {
            if (auto const self = weak.lock())
                self->acted(guid, epoch, reply, done);
        });
    if (!seqs)
    {
        m_log.error("{}: what character {} asks the store cannot be sent: {}", m_name, guid, seqs.error().message);
        return false;
    }
    held.acting = true;
    return true;
}

bool Keeper::act(Guid guid, PostAction const& action, Acted done)
{
    return std::visit([&](auto const& one) { return act_as(guid, one, std::move(done)); }, action);
}

void Keeper::acted(Guid guid, Epoch epoch, cm::expected<msg::EconomyReply, link::Error> const& reply, Acted const& done)
{
    auto const at = m_held.find(guid);
    if (at == m_held.end() || at->second.epoch != epoch)
        return;
    auto& held = at->second;
    held.acting = false;
    if (!reply && reply.error().code == link::Errc::refused) // it is being dropped: lose()
        return;
    bool const is_done = reply && reply->result == msg::EconomyResult::ok;
    if (is_done)
        for (auto const& change : reply->changes)
            if (change.character == guid)
            {
                take_change(held.sent, change);
                if (held.leaves_then)
                    take_change(held.rows, change);
            }
    bool const whole = std::exchange(held.whole_then, false);
    if (held.leaves_then)
        return write(guid, held, true, whole);
    if (!done(reply ? &*reply : nullptr))
    {
        m_log.error("{}: what the store did for character {} cannot be done here: it is out, as it is there", m_name, guid);
        asio::post(m_io, [weak = weak_from_this(), guid, epoch] {
            auto const self = weak.lock();
            if (!self || self->m_stopped)
                return;
            if (auto const one = self->m_held.find(guid); one != self->m_held.end() && one->second.epoch == epoch)
                self->lose(guid);
        });
        return;
    }
    if (!whole)
        return;
    if (auto const still = m_held.find(guid); still != m_held.end() && !still->second.acting && !still->second.last)
    {
        take_state(guid, still->second);
        write(guid, still->second, false, true);
    }
}

void Keeper::look(Guid guid, PostQuestion const& question, std::function<void(PostAnswer const&)> done)
{
    auto const at = m_held.find(guid);
    auto const to = m_ready && !m_stopped && at != m_held.end() ? m_link->connection() : nullptr;
    if (!to)
        return done({});
    std::visit(
        [&](auto asked) {
            if constexpr (requires { asked.character; })
            {
                asked.character = guid;
                asked.epoch = at->second.epoch;
            }
            using Reply = typename decltype(asked)::Reply;
            to->request(asked, [done = std::move(done), alive = weak_from_this()](cm::expected<Reply, link::Error> const& reply) {
                if (auto const self = alive.lock(); self && !self->m_stopped)
                    done(reply ? PostAnswer{*reply} : PostAnswer{});
            });
        },
        question);
}

void Keeper::leave(Guid guid, WorldLeftReason why)
{
    auto const at = m_held.find(guid);
    if (at == m_held.end() || !at->second.in_world || at->second.last)
        return;
    if (at->second.leaves_then)
        return;
    at->second.why = why;
    take_state(guid, at->second);
    if (at->second.acting) // what it has is not known until the store answers
    {
        at->second.leaves_then = true;
        return;
    }
    write(guid, at->second, true, false);
}

void Keeper::soon(Guid guid)
{
    if (auto const at = m_held.find(guid); at != m_held.end())
        at->second.next = {};
}

void Keeper::turn(std::chrono::steady_clock::time_point now)
{
    for (auto& [guid, held] : m_held)
        if (held.in_world && !held.last && !held.acting && now >= held.next)
        {
            held.next = now + m_options.every;
            take_state(guid, held);
            write(guid, held, false, false);
        }
    ask_names(now);
    ask_reserves(now);
}

void Keeper::ask_names(std::chrono::steady_clock::time_point now)
{
    auto const to = m_ready ? m_link->connection() : nullptr;
    if (!to || now < m_names_next)
        return;
    while (!m_unnamed.empty())
    {
        msg::NameQuery query;
        while (!m_unnamed.empty() && query.characters.size() < msg::max_name_query)
            query.characters.push_back(m_unnamed.extract(m_unnamed.begin()).value());
        to->request(query, [weak = weak_from_this(), asked = query.characters](cm::expected<msg::NameList, link::Error> const& answer) {
            auto const self = weak.lock();
            if (!self || self->m_stopped)
                return;
            if (!answer) // it is away, or has too much to do: again
            {
                self->m_unnamed.insert(asked.begin(), asked.end());
                self->m_names_next = std::chrono::steady_clock::now() + self->m_options.again;
                return;
            }
            for (auto const& one : answer->names)
                self->m_handlers.named(one);
        });
    }
}

void Keeper::reserve(msg::ReserveKind kind, std::uint32_t count)
{
    if (!m_reserves.contains(kind))
        m_reserves[kind] = Reserve{.key = m_keys.next(), .count = count, .next = {}};
}

void Keeper::ask_reserves(std::chrono::steady_clock::time_point now)
{
    auto const to = m_ready ? m_link->connection() : nullptr;
    if (!to)
        return;
    std::vector<msg::IdReserve> all;
    for (auto& [kind, one] : m_reserves)
        if (!one.asked && now >= one.next)
        {
            one.asked = true;
            all.push_back({.key = one.key, .kind = kind, .count = one.count});
        }
    for (auto const& wanted : all)
        to->request(wanted, [weak = weak_from_this(), kind = wanted.kind](cm::expected<msg::IdRange, link::Error> const& given) {
            auto const self = weak.lock();
            if (!self || self->m_stopped)
                return;
            auto& one = self->m_reserves[kind];
            one.asked = false;
            if (!given || given->result != msg::IdResult::ok)
            {
                one.next = std::chrono::steady_clock::now() + self->m_options.again;
                if (given && given->result != msg::IdResult::unavailable && !std::exchange(one.refused, true))
                    self->m_log.error("{}: the store gives no more numbers (kind {})", self->m_name, static_cast<int>(kind));
                return;
            }
            self->m_reserves.erase(kind);
            if (self->m_handlers.reserved)
                self->m_handlers.reserved(kind, given->first, given->last);
        });
}

void Keeper::acknowledged(msg::DurableAck const& ack)
{
    std::vector<std::pair<Guid, WorldLeftReason>> out;
    for (auto const& entry : ack.entries)
    {
        auto const at = m_held.find(entry.character);
        if (at == m_held.end() || at->second.epoch != entry.epoch)
            continue;
        if (auto const last = at->second.last; !last || *last > entry.seq)
            continue;
        out.emplace_back(entry.character, at->second.why);
        m_held.erase(at);
    }
    std::vector<std::function<void()>> kept; // one of the two says it for both
    std::erase_if(m_exchanges, [&](Exchange& one) {
        bool const is = std::ranges::any_of(one.parts, [&](link::Numbered const& part) {
            return std::ranges::any_of(ack.entries, [&](auto const& entry) { return entry.character == part.entity && entry.epoch == part.epoch && entry.seq >= part.seq; });
        });
        if (is)
            kept.push_back(std::move(one.kept));
        return is;
    });
    m_outbox->acknowledge(ack);
    for (auto const& say : kept)
        say();
    for (auto const& [guid, why] : out)
        m_handlers.left(guid, why);
}

// Not ours any more: what was not written is lost, and nothing more is. So is the other one of an exchange that the store said nothing of: as
// a whole, it would have what it was given, and that may be written nowhere else as gone. Both are as the store has them.
void Keeper::lose(Guid guid)
{
    std::vector<link::Numbered> others;
    for (auto const& one : m_exchanges)
        if (std::ranges::contains(one.parts, guid, &link::Numbered::entity))
            std::ranges::copy_if(one.parts, std::back_inserter(others), [&](link::Numbered const& part) { return part.entity != guid; });
    m_outbox->drop(guid);
    std::erase_if(m_exchanges, [&](Exchange const& one) { return std::ranges::contains(one.parts, guid, &link::Numbered::entity); });
    if (auto const at = m_held.find(guid); at != m_held.end())
    {
        auto const done = std::move(at->second.done);
        bool const was_in = at->second.in_world;
        m_held.erase(at);
        if (was_in)
            m_handlers.left(guid, WorldLeftReason::lost);
        else if (done)
            done(cm::unexpected(WorldEnterResult::not_given));
    }
    for (auto const& other : others)
        if (auto const at = m_held.find(static_cast<Guid>(other.entity)); at != m_held.end() && at->second.epoch == other.epoch)
            lose(at->first);
}

} // namespace cm::map
