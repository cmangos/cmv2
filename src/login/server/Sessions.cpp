// SPDX-License-Identifier: MIT
#include "login/server/Sessions.h"

#include "login/protocol/SessionProof.h"
#include "login/server/Memory.h"

#include <algorithm>
#include <ranges>

namespace cm::login
{

namespace msg = link::msg;
using Verdict = msg::SessionVerdict;

namespace
{

// Going back to the list of realms and in again is one proof: nobody does it that often with one login.
constexpr std::size_t max_proofs = 512;

// Long enough to start the game again after its connection, or the machine, fell.
constexpr std::int64_t place_kept = 600;
// Longer than a relay holds the answer that opens a session.
constexpr std::int64_t opening_takes = 2;

bool is_banned(AccountRecord const& account, std::int64_t now)
{
    return std::ranges::any_of(account.bans, [now](AccountBan const& ban) { return !ban.expires_at || *ban.expires_at > now; });
}

Sessions::Stated stated(AccountRecord const& account, std::int64_t now)
{
    return {.security = std::min(account.gm_level, link::limits::max_security),
        .muted_until = account.muted_until.value_or(0) > now ? account.muted_until : std::nullopt, .flags = account.flags};
}

msg::AccountFact facts_of(AccountRecord const& account, std::int64_t now)
{
    auto const known = stated(account, now);
    msg::AccountFact out;
    out.account = account.id;
    out.security = known.security;
    out.expansion = link::last_expansion;
    if (known.muted_until)
        out.mute_remaining_s = static_cast<std::uint32_t>(std::min<std::int64_t>(*known.muted_until - now, UINT32_MAX));
    out.flags = known.flags;
    return out;
}

} // namespace

Sessions::Sessions(AccountMemory& accounts, SessionKeyStore const& keys, RealmSource const& realms)
    : m_accounts(accounts), m_keys(keys), m_realms(realms)
{
}

Verdict Sessions::allowed(AccountRecord const& account, msg::SessionOpen const& asked, std::int64_t now) const
{
    auto const banned_address = m_accounts.is_ip_banned(asked.address, now);
    if (is_banned(account, now) || (banned_address && *banned_address))
        return Verdict::banned;
    if (account.ip_locked && account.locked_ip != asked.address)
        return Verdict::locked_to_other_ip;
    auto const realms = m_realms.realms();
    auto const realm = std::ranges::find(realms, std::uint32_t{asked.realm}, &RealmEntry::id);
    if (realm == realms.end())
        return Verdict::realm_closed;
    if (!account.clients.allows_build(asked.build) || std::ranges::find(realm->builds, asked.build) == realm->builds.end())
        return Verdict::build_refused;
    bool const staff_only = realm->state == RealmState::locked && account.gm_level == 0;
    if (!realm->is_open || staff_only || account.gm_level < realm->allowed_security)
        return Verdict::realm_closed;
    return Verdict::ok;
}

Sessions::Opening Sessions::open(std::uint64_t relay, msg::SessionOpen const& asked, std::int64_t now)
{
    Opening out;
    auto& answer = out.answer;
    auto const account = m_accounts.find_account(asked.account, now);
    if (!account)
        return out; // unavailable
    auto const* const found = *account ? &account->value() : nullptr; // NOLINT(bugprone-unchecked-optional-access): asked just before
    if (found == nullptr || found->deleting)
    {
        answer.verdict = Verdict::unknown_account;
        return out;
    }
    auto const& known = *found;
    auto const login = m_keys.find(asked.account, now);
    if (!login || login->account_id != known.id)
    {
        answer.verdict = Verdict::no_session_key;
        return out;
    }
    if (client_family_of(asked.build) != asked.client_family || !check_session_proof(asked.client_family, asked.account, login->key, asked.proof))
    {
        answer.verdict = Verdict::bad_proof;
        return out;
    }
    Proof proof{};
    std::ranges::copy(asked.proof, proof.begin()); // of this size: it was checked
    Id const id{relay, asked.session};
    auto const older = m_by_account.find(known.id);
    bool const again = older != m_by_account.end() && older->second == id; // its answer was lost
    auto& given = m_given[known.id];
    if (given.key != login->key)
        given = {.key = login->key, .proofs = {}};
    if (!again && given.proofs.contains(proof))
    {
        answer.verdict = Verdict::bad_proof;
        return out;
    }
    if (!again && given.proofs.size() >= max_proofs)
    {
        answer.verdict = Verdict::no_session_key; // it logs in again
        return out;
    }

    // Its client reads what follows encrypted.
    answer.account = known.id;
    answer.session_key.assign(login->key.begin(), login->key.end());
    answer.verdict = allowed(known, asked, now);
    if (answer.verdict != Verdict::ok)
        return out;
    if (!has_room(known, asked.realm, now))
    {
        answer.verdict = Verdict::realm_closed;
        out.full = true;
        return out;
    }
    if (!again && older != m_by_account.end())
    {
        out.in_the_way = m_held.at(older->second);
        answer.verdict = Verdict::unavailable;
        return out;
    }
    answer.facts = facts_of(known, now);
    if (again)
        return out;
    given.proofs.insert(proof);
    hold({.id = id, .account = known.id, .name = known.name, .family = asked.client_family, .realm = asked.realm, .security = answer.facts.security, .proof = proof});
    return out;
}

// Whoever has a session there, this one or an older one, or had one just before, takes nobody's place.
bool Sessions::has_room(AccountRecord const& account, std::uint8_t realm, std::int64_t now) const
{
    if (account.gm_level > 0)
        return true;
    auto const realms = m_realms.realms();
    auto const its = std::ranges::find(realms, std::uint32_t{realm}, &RealmEntry::id);
    if (its == realms.end() || its->max_players == 0 || players(realm) < its->max_players)
        return true;
    if (auto const older = m_by_account.find(account.id); older != m_by_account.end() && m_held.at(older->second).realm == realm)
        return true;
    auto const kept = m_kept.find(account.id);
    return kept != m_kept.end() && kept->second.realm == realm && kept->second.until > now;
}

void Sessions::hold(Held held)
{
    let_go(held.id); // the same number, of another account: of a relay that began again
    ++m_players[held.realm];
    m_by_account.insert_or_assign(held.account, held.id);
    m_held.insert_or_assign(held.id, std::move(held));
}

std::optional<Sessions::Held> Sessions::let_go(Id id)
{
    auto const held = m_held.extract(id);
    if (!held)
        return std::nullopt;
    m_by_account.erase(held.mapped().account);
    --m_players[held.mapped().realm];
    return std::move(held.mapped());
}

bool Sessions::close(Id id, std::int64_t now)
{
    auto const gone = let_go(id);
    if (!gone)
        return false;
    m_kept.insert_or_assign(gone->account, Kept{.realm = gone->realm, .until = now + place_kept});
    return true;
}

void Sessions::forget(Id id)
{
    if (auto const gone = let_go(id))
        m_given[gone->account].proofs.erase(gone->proof);
}

std::optional<msg::KickReason> Sessions::why_not(std::uint32_t account, std::int64_t now) const
{
    auto const known = m_accounts.find_by_id(account, now);
    if (!known || known->deleting)
        return msg::KickReason::deleted;
    if (is_banned(*known, now))
        return msg::KickReason::banned;
    return std::nullopt;
}

std::vector<std::uint64_t> Sessions::adopt(std::uint64_t relay, std::vector<msg::RelaySession> const& declared, std::int64_t now)
{
    std::set<std::uint64_t> named;
    for (auto const& one : declared)
        named.insert(one.session);
    std::vector<Id> gone;
    for (auto const& id : m_held | std::views::keys)
        if (id.relay == relay && !named.contains(id.session))
            gone.push_back(id);
    for (auto const& id : gone)
        close(id, now);

    std::vector<std::uint64_t> refused;
    auto const realms = m_realms.realms();
    for (auto const& one : declared)
    {
        Id const id{relay, one.session};
        if (auto const held = m_held.find(id); held != m_held.end() && held->second.account == one.account)
            continue;
        auto const known = m_accounts.find_by_id(one.account, now);
        auto const realm = std::ranges::find(realms, std::uint32_t{one.realm}, &RealmEntry::id);
        if (!known || why_not(one.account, now) || m_by_account.contains(one.account) || m_held.contains(id) || realm == realms.end())
        {
            refused.push_back(one.session);
            continue;
        }
        auto const family = realm->builds.empty() ? std::nullopt : client_family_of(realm->builds.front());
        hold({.id = id, .account = one.account, .name = known->name, .family = family.value_or(""), .realm = one.realm, .security = facts_of(*known, now).security});
    }
    return refused;
}

std::vector<std::pair<Sessions::Held, msg::KickReason>> Sessions::ended(std::int64_t now) const
{
    std::vector<std::pair<Held, msg::KickReason>> out;
    for (auto const& held : m_held | std::views::values)
        if (auto const why = why_not(held.account, now))
            out.emplace_back(held, *why);
    return out;
}

std::vector<Sessions::Held> Sessions::all() const
{
    auto const held = m_held | std::views::values;
    return {held.begin(), held.end()};
}

Sessions::Held const* Sessions::find(Id id) const
{
    auto const held = m_held.find(id);
    return held == m_held.end() ? nullptr : &held->second;
}

std::uint32_t Sessions::players(std::uint8_t realm) const
{
    auto const there = m_players.find(realm);
    return there == m_players.end() ? 0 : there->second;
}

msg::AccountFact Sessions::tell(Id id, Tells when, std::int64_t now)
{
    auto const held = m_held.find(id);
    if (held == m_held.end())
        return {};
    auto const known = m_accounts.find_by_id(held->second.account, now);
    if (!known)
        return {};
    auto const now_so = stated(*known, now);
    held->second.told = now_so;
    held->second.security = now_so.security;
    if (when == Tells::opening)
        held->second.deaf_until = now + opening_takes;
    return facts_of(*known, now);
}

std::vector<msg::AccountFact> Sessions::changed(std::int64_t now)
{
    std::vector<msg::AccountFact> out;
    for (auto& [id, held] : m_held)
    {
        if (!held.told || held.deaf_until > now) // seen at a later look
            continue;
        auto const known = m_accounts.find_by_id(held.account, now);
        if (!known || stated(*known, now) == *held.told)
            continue;
        // A silence that ran out by itself: the relay counted it too.
        if (auto one = *held.told; one.muted_until && *one.muted_until <= now)
            if (one.muted_until.reset(); one == stated(*known, now))
            {
                held.told = one;
                continue;
            }
        out.push_back(tell(id, Tells::later, now));
    }
    return out;
}

void Sessions::purge(std::int64_t now)
{
    std::erase_if(m_kept, [now](auto const& one) { return one.second.until <= now; });
}

} // namespace cm::login
