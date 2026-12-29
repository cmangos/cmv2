// SPDX-License-Identifier: MIT
#include "vault/server/Holders.h"

#include <cm/link/Codec.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <format>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

// A character as the database has it, for a session that wants it.
struct Holders::Candidate
{
    std::optional<Character> character; // of any realm of this base
    Lease lease;
};

namespace
{

cm::expected<std::optional<std::int64_t>, store::Error> realm_of(store::Database& db, std::int64_t character)
{
    return db.scalar_int64("SELECT realm_id FROM character_identity WHERE character_id = ? AND deleted_at IS NULL", character);
}

msg::Position position_of(Place const& place)
{
    msg::Position out;
    out.map = static_cast<std::uint32_t>(place.at.map);
    out.instance = static_cast<std::uint32_t>(place.instance.value_or(0));
    out.zone = static_cast<std::uint32_t>(place.zone);
    out.x = static_cast<float>(place.at.x);
    out.y = static_cast<float>(place.at.y);
    out.z = static_cast<float>(place.at.z);
    out.orientation = static_cast<float>(place.at.orientation);
    return out;
}

} // namespace

Holders::Holders(Bases& bases, cm::log::Log& log, HolderTimes times, std::function<std::int64_t()> unix_now, AskBack ask_back)
    : m_bases(bases), m_log(log), m_times(times), m_unix_now(std::move(unix_now)), m_ask_back(std::move(ask_back))
{
}

Holders::Map& Holders::map_of(ProcessId process)
{
    auto const [at, is_new] = m_maps.try_emplace(process);
    if (is_new)
        at->second.silent_since = Clock::now();
    return at->second;
}

// Nothing is taken from a map that lives.
bool Holders::lives(ProcessId process) const
{
    auto const at = m_maps.find(process);
    if (at == m_maps.end() || at->second.dead)
        return false;
    return at->second.linked || Clock::now() - at->second.silent_since < m_times.silence;
}

Holders::Held* Holders::held_by(ProcessId process, Key const& key, Epoch epoch)
{
    auto const at = m_held.find(key);
    return at == m_held.end() || at->second.changing || at->second.process != process || at->second.epoch != epoch ? nullptr : &at->second;
}

void Holders::ask_back(Key const& key, Held& held)
{
    auto const now = Clock::now();
    if (held.asked_back && now - *held.asked_back < m_times.ask_again)
        return; // it answers that it heard before its last write comes, and may have dropped it since: asked again later
    held.asked_back = now;
    m_ask_back(held.process, key.character, held.epoch, msg::ReturnReason::login_elsewhere);
}

void Holders::free(std::vector<Key> const& keys, Left left, std::function<void(bool)> const& done)
{
    std::map<std::int64_t, std::vector<HeldBy>> by_realm;
    for (auto const& key : keys)
    {
        auto const at = m_held.find(key);
        if (at == m_held.end() || at->second.changing)
            continue;
        at->second.changing = true;
        by_realm[key.realm].push_back({key.character, at->second.process, at->second.epoch});
    }
    if (by_realm.empty())
        return done(true);
    struct Rest
    {
        std::size_t realms = 0;
        bool all = true;
    };
    auto const rest = std::make_shared<Rest>(by_realm.size());
    for (auto& [realm, freed] : by_realm)
        m_bases.change(realm, [freed, left](store::Database& db) { return free_leases(db, freed, left); },
            [this, realm, freed, rest, done](Bases::Status const& status) {
                for (auto const& one : freed)
                {
                    auto const at = m_held.find({realm, static_cast<std::uint32_t>(one.character)});
                    if (at == m_held.end() || at->second.process != one.process || at->second.epoch != one.epoch)
                        continue; // its last write came first
                    if (status)
                        m_held.erase(at);
                    else
                        at->second.changing = false;
                }
                rest->all = rest->all && status.has_value();
                if (--rest->realms == 0)
                    done(rest->all);
            });
}

// --- The login service ---

void Holders::reserve(msg::LeaseReserve const& wanted, std::function<void(msg::Reserved)> done)
{
    if (m_closed || !m_bases.knows(wanted.realm))
        return done({});
    auto const found = std::make_shared<Candidate>();
    m_bases.look(
        wanted.realm,
        [found, wanted](store::Database& db) -> Bases::Status {
            auto const realm = realm_of(db, wanted.character);
            if (!realm)
                return cm::unexpected(realm.error());
            found->character.reset();
            if (!realm->has_value())
                return {};
            auto character = find_character(db, **realm, wanted.character);
            if (!character)
                return cm::unexpected(character.error().error);
            found->character = std::move(*character);
            auto lease = find_lease(db, wanted.character);
            if (!lease)
                return cm::unexpected(lease.error());
            found->lease = *lease;
            return {};
        },
        [this, found, wanted, done = std::move(done)](Bases::Status const& status) {
            if (!status || m_closed)
                return done({});
            decide(wanted, *found, done);
        });
}

Holders::InTheWay Holders::make_way(std::uint32_t account, std::optional<Key> const& itself)
{
    InTheWay out;
    for (auto& [other, held] : m_held)
    {
        bool const is_it = other == itself;
        if (!is_it && held.account != account)
            continue;
        if (!held.changing && !lives(held.process))
        {
            out.left_behind.push_back(other);
            continue;
        }
        out.busy = true;
        if (held.changing)
            continue;
        if (!is_it && !held.kept_waiting)
            held.kept_waiting = Clock::now();
        // Another one leaves by itself, its player gone; not at once if no map loaded it.
        if (is_it || !held.loaded || Clock::now() - *held.kept_waiting >= m_times.other_leaves)
            ask_back(other, held);
    }
    return out;
}

void Holders::send_away(std::uint32_t account, std::function<void(bool)> const& done)
{
    if (m_closed)
        return done(false);
    std::erase_if(m_reserved, [account](auto const& one) { return one.second.account == account; });
    auto const [busy, left_behind] = make_way(account, std::nullopt);
    free(left_behind, Left::where_it_comes_back, [busy, done](bool freed) { done(freed && !busy); });
}

void Holders::decide(msg::LeaseReserve const& wanted, Candidate const& found, std::function<void(msg::Reserved)> const& done)
{
    if (!found.character)
        return done({msg::ReserveResult::not_found, {}, 0});
    msg::Reserved answer{msg::ReserveResult::busy, position_of(found.character->place), found.lease.epoch};
    auto const say = [&](msg::ReserveResult result) {
        answer.result = result;
        done(answer);
    };
    if (found.character->realm != wanted.realm)
        return say(msg::ReserveResult::wrong_realm);
    if (found.character->account != wanted.account)
        return say(msg::ReserveResult::not_owner);
    if (found.lease.set_aside)
        return say(msg::ReserveResult::quarantined);
    if (found.character->must_rename)
        return say(msg::ReserveResult::must_rename);

    // Itself, or another of the account: in the world of a living map, it leaves first. Of one that is gone, it is taken from it.
    Key const key{wanted.realm, wanted.character};
    auto const [busy, left_behind] = make_way(wanted.account, key);
    if (busy)
        return say(msg::ReserveResult::busy);
    if (!left_behind.empty())
    {
        m_log.info("character {} of realm {}: taken from a map that is gone", wanted.character, wanted.realm);
        return free(left_behind, Left::where_it_comes_back, [this, wanted, done](bool freed) {
            if (!freed)
                return done({});
            reserve(wanted, done); // it may be elsewhere now
        });
    }
    m_reserved[key] = {{wanted.relay, wanted.session}, wanted.account, Clock::now() + m_times.reservation};
    say(msg::ReserveResult::reserved);
}

void Holders::grant(msg::LeaseGrant const& wanted, std::optional<std::int64_t> realm, std::function<void(msg::Granted)> done)
{
    if (m_closed || !m_bases.knows(wanted.realm) || map_of(wanted.holder).dead)
        return done({});
    if (realm != wanted.realm)
        return done({msg::GrantResult::wrong_realm, 0});
    Key const key{wanted.realm, wanted.character};
    Session const session{wanted.relay, wanted.session};
    if (auto const at = m_held.find(key); at != m_held.end() && at->second.session == session && at->second.process == wanted.holder)
        // Asked again: its answer was lost, or is not there yet.
        return done(at->second.changing ? msg::Granted{} : msg::Granted{msg::GrantResult::granted, at->second.epoch});
    auto const reserved = m_reserved.find(key);
    if (reserved == m_reserved.end() || reserved->second.session != session || Clock::now() > reserved->second.until)
        return done({msg::GrantResult::not_reserved, 0});
    auto const account = reserved->second.account;
    if (m_held.contains(key) || std::ranges::any_of(m_held, [&](auto const& one) { return one.second.account == account; }))
        return done({msg::GrantResult::busy, 0});

    auto& map = map_of(wanted.holder);
    if (!map.linked)
        map.silent_since = Clock::now(); // the login service sees it: it has its whole minute
    auto& held = m_held[key];
    held.process = wanted.holder;
    held.session = session;
    held.account = account;
    held.given_at = Clock::now();
    auto const epoch = std::make_shared<std::optional<Epoch>>();
    m_bases.change(
        wanted.realm,
        [epoch, wanted, now = m_unix_now()](store::Database& db) -> Bases::Status {
            auto const taken = take(db, wanted.realm, wanted.character, wanted.holder, now);
            if (!taken)
                return cm::unexpected(taken.error());
            *epoch = *taken;
            return {};
        },
        [this, key, epoch, process = wanted.holder, done = std::move(done)](Bases::Status const& status) {
            if (!status)
            {
                m_held.erase(key);
                return done({}); // still reserved
            }
            m_reserved.erase(key);
            if (!*epoch)
            {
                m_held.erase(key);
                return done({msg::GrantResult::not_reserved, 0}); // deleted, or set aside, since
            }
            auto& now_held = m_held.at(key);
            now_held.epoch = **epoch;
            now_held.changing = false;
            ++m_stats.given;
            if (map_of(process).dead) // meanwhile
                return free({key}, Left::where_it_is, [done](bool) { done({}); });
            done({msg::GrantResult::granted, **epoch});
        });
}

std::optional<Holders::Now> Holders::held_now(std::int64_t realm, std::uint32_t character) const
{
    auto const at = m_held.find({realm, character});
    return at == m_held.end() || at->second.changing ? std::nullopt : std::optional{Now{at->second.process, at->second.epoch}};
}

void Holders::find(msg::HolderOf const& wanted, std::function<void(std::optional<msg::Holder>)> done)
{
    auto const answer = std::make_shared<msg::Holder>();
    m_bases.look(
        wanted.realm,
        [answer, wanted](store::Database& db) -> Bases::Status {
            auto const realm = realm_of(db, wanted.character);
            if (!realm)
                return cm::unexpected(realm.error());
            answer->found = *realm == std::int64_t{wanted.realm};
            auto const lease = find_lease(db, wanted.character);
            if (!lease)
                return cm::unexpected(lease.error());
            answer->epoch = lease->epoch;
            return {};
        },
        [this, answer, wanted, done = std::move(done)](Bases::Status const& status) {
            if (!status)
                return done({});
            Key const key{wanted.realm, wanted.character};
            if (auto const at = m_held.find(key); at != m_held.end() && at->second.epoch != 0)
            {
                answer->state = at->second.asked_back ? msg::LeaseState::recalling : msg::LeaseState::held;
                answer->process = at->second.process;
                answer->epoch = at->second.epoch;
            }
            else if (m_reserved.contains(key))
                answer->state = msg::LeaseState::reserved;
            done(answer->found ? *answer : msg::Holder{});
        });
}

void Holders::dead(ProcessId process, std::function<void(bool)> const& done)
{
    auto& map = map_of(process);
    map.dead = true;
    map.linked = false;
    std::vector<Key> keys;
    bool others = false; // being given to it, or freed already: not on the disk yet
    for (auto const& [key, held] : m_held)
        if (held.process == process)
        {
            others = others || held.changing;
            keys.push_back(key);
        }
    if (!keys.empty() && !others)
        m_log.info("map process {} is gone: {} characters are free, as their last save left them", process, keys.size());
    free(keys, Left::where_it_comes_back, [others, done](bool written) { done(written && !others); });
}

// --- A map ---

void Holders::hello(MapOf const& map, std::vector<msg::HeldLease> const& held, std::function<void(std::optional<Welcome>)> done)
{
    auto& known = map_of(map.process);
    known.linked = !known.dead;
    Welcome welcome;
    std::vector<Key> kept;
    for (auto const& one : held)
    {
        Key const key{map.realm, one.character};
        auto* const mine = known.dead ? nullptr : held_by(map.process, key, one.epoch);
        welcome.leases.push_back({one.character, mine != nullptr ? msg::LeaseVerdict::keep : msg::LeaseVerdict::drop, 0, 0, 0});
        if (mine == nullptr)
            continue;
        mine->loaded = true;
        kept.push_back(key);
    }
    std::ranges::sort(kept);
    std::vector<Key> forgotten;
    for (auto const& [key, one] : m_held)
        if (one.process == map.process && !one.changing && !std::ranges::binary_search(kept, key))
        {
            forgotten.push_back(key);
            welcome.freed.push_back(key.character);
        }
    free(forgotten, Left::where_it_is, [this, realm = map.realm, welcome = std::move(welcome), done = std::move(done)](bool freed) {
        if (!freed)
            return done({});
        // How far each is written, once what came by its last link is.
        auto const answer = std::make_shared<Welcome>(welcome);
        m_bases.look(
            realm,
            [answer](store::Database& db) -> Bases::Status {
                for (auto& one : answer->leases)
                {
                    if (one.verdict != msg::LeaseVerdict::keep)
                        continue;
                    auto const lease = find_lease(db, one.character);
                    if (!lease)
                        return cm::unexpected(lease.error());
                    one.last_applied = lease->last_seq;
                }
                return {};
            },
            [answer, done](Bases::Status const& status) { done(status ? std::optional{std::move(*answer)} : std::nullopt); });
    });
}

void Holders::link_down(ProcessId process)
{
    auto& map = map_of(process);
    map.linked = false;
    map.silent_since = Clock::now();
}

void Holders::load(
    MapOf const& map, std::uint32_t character, Epoch epoch, std::function<void(std::optional<msg::CharacterImageReply>)> done)
{
    if (auto* const held = held_by(map.process, {map.realm, character}, epoch))
        held->loaded = true;
    auto const reply = std::make_shared<msg::CharacterImageReply>();
    m_bases.look(
        map.realm,
        [reply, map, character, epoch, now = m_unix_now()](store::Database& db) -> Bases::Status {
            auto read = vault::load(db, map, character, epoch, now);
            if (!read)
                return cm::unexpected(read.error());
            *reply = std::move(*read);
            return {};
        },
        [this, reply, map, character, epoch, done = std::move(done)](Bases::Status const& status) {
            if (!status)
                return done({});
            if (reply->result == msg::LoadResult::ok && held_by(map.process, {map.realm, character}, epoch) == nullptr)
                *reply = {msg::LoadResult::not_holder, {}}; // taken from it while it was read
            ++m_stats.loads;
            done(std::move(*reply));
        });
}

void Holders::write(MapOf const& map, std::vector<msg::WriteEntry> writes, std::vector<msg::ItemUnits> consumed,
    std::function<void(std::span<Answer const>)> done)
{
    struct Work
    {
        std::vector<msg::WriteEntry> writes;
        std::vector<msg::ItemUnits> consumed;
        std::vector<Answer> answers;
        News news;
    };
    auto const work = std::make_shared<Work>(std::move(writes), std::move(consumed));
    std::size_t bytes = 0;
    for (auto const& one : work->writes)
        bytes += link::encoded_size(one);
    m_bases.save(
        map.realm, bytes,
        [work, map, now = m_unix_now()](store::Database& db) -> Bases::Status {
            work->news = {};
            auto answers = save(db, work->news, map, work->writes, work->consumed, now);
            if (!answers)
                return cm::unexpected(answers.error());
            work->answers = std::move(*answers);
            return {};
        },
        [this, work, map, done = std::move(done)](Bases::Status const& status) {
            if (!status)
            {
                m_log.debug("map process {}: {} writes wait for its database: {}", map.process, work->writes.size(),
                    store::describe(status.error()));
                return done({});
            }
            if (m_on_news && !work->news.groups.empty())
                m_on_news(work->news);
            for (std::size_t i = 0; i < work->answers.size(); ++i)
            {
                auto const& write = work->writes[i];
                auto const& answer = work->answers[i];
                ++(answer.verdict == Verdict::applied ? m_stats.writes : m_stats.refused);
                if (answer.verdict == Verdict::invalid)
                    m_log.error("character {} of realm {} is set aside, as its last good save left it: map process {} wrote what it cannot "
                                "hold: {} (cm char resume)",
                        write.character, map.realm, map.process, answer.why);
                // Nobody holds it any more: the database says so.
                Key const key{map.realm, write.character};
                if (auto const at = m_held.find(key); (answer.released || answer.verdict == Verdict::invalid) && at != m_held.end() &&
                    at->second.process == map.process && at->second.epoch == write.epoch)
                    m_held.erase(at);
            }
            done(work->answers);
        });
}

void Holders::refuse(MapOf const& map, std::uint32_t character, Epoch epoch, std::string const& why,
    std::function<void(std::optional<msg::QuarantineResult>)> done)
{
    auto const result = std::make_shared<msg::QuarantineResult>();
    m_bases.change(
        map.realm,
        [result, map, character, epoch, why, now = m_unix_now()](store::Database& db) -> Bases::Status {
            auto const realm = realm_of(db, character);
            if (!realm)
                return cm::unexpected(realm.error());
            auto const lease = find_lease(db, character);
            if (!lease)
                return cm::unexpected(lease.error());
            *result = *realm != map.realm ? msg::QuarantineResult::not_found
                : lease->set_aside || (lease->process == map.process && lease->epoch == epoch) ? msg::QuarantineResult::quarantined
                                                                                                : msg::QuarantineResult::not_holder;
            return *result == msg::QuarantineResult::quarantined && !lease->set_aside ? set_aside(db, character, why, now) : Bases::Status{};
        },
        [this, result, map, character, epoch, why, done = std::move(done)](Bases::Status const& status) {
            if (!status)
                return done({});
            if (*result == msg::QuarantineResult::quarantined)
            {
                m_log.error("character {} of realm {} is set aside: map process {} cannot play it: {} (cm char resume)", character, map.realm,
                    map.process, why);
                if (held_by(map.process, {map.realm, character}, epoch) != nullptr)
                    m_held.erase({map.realm, character});
            }
            done(*result);
        });
}

void Holders::not_loaded(ProcessId process, std::uint32_t character, Epoch epoch)
{
    for (auto const& [key, held] : m_held)
        if (key.character == character && held.process == process && held.epoch == epoch)
            return free({key}, Left::where_it_is, [](bool) {});
}

// --- Time ---

void Holders::tick()
{
    auto const now = Clock::now();
    std::erase_if(m_reserved, [&](auto const& one) { return now > one.second.until; });
    std::vector<Key> unused;
    for (auto const& [key, held] : m_held)
        if (!held.changing && !held.loaded && now - held.given_at >= m_times.never_loaded)
            unused.push_back(key);
    free(unused, Left::where_it_is, [](bool) {});
}

void Holders::close()
{
    m_closed = true;
}

HolderStats Holders::stats() const
{
    auto out = m_stats;
    out.held = m_held.size();
    out.reserved = m_reserved.size();
    return out;
}

} // namespace cm::vault
