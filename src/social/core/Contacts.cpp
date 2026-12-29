// SPDX-License-Identifier: MIT
#include "social/core/Contacts.h"

#include <algorithm>

namespace cm::social
{

namespace msg = link::msg;

Contacts::Contacts(RealmId realm, ContactLimits limits) : m_realm(realm), m_limits(limits) {}

void Contacts::entered(Guid guid)
{
    if (m_lists.try_emplace(guid).second)
        m_want.insert(guid);
}

void Contacts::offline(Guid guid)
{
    auto const it = m_lists.find(guid);
    if (it == m_lists.end())
        return;
    unindex(guid, it->second);
    m_lists.erase(it);
    m_want.erase(guid);
    m_loading.erase(guid);
}

void Contacts::connected()
{
    m_connected = true;
    ++m_counters.revalidations;
    m_retry_at = {};
    m_loading.clear();
    for (auto const& [guid, list] : m_lists)
        m_want.insert(guid);
}

void Contacts::disconnected()
{
    m_connected = false;
    for (auto const& [guid, generation] : m_loading)
    {
        if (m_lists.contains(guid))
            m_want.insert(guid);
    }
    m_loading.clear();
}

std::optional<msg::ContactsLoad> Contacts::next_load(Clock::time_point now)
{
    if (!m_connected || m_want.empty() || now < m_retry_at)
        return std::nullopt;
    msg::ContactsLoad out;
    out.realm = m_realm;
    while (!m_want.empty() && out.characters.size() < msg::contacts_load_characters)
    {
        auto const guid = *m_want.begin();
        m_want.erase(m_want.begin());
        if (auto const list = m_lists.find(guid); list != m_lists.end())
        {
            out.characters.push_back(guid);
            m_loading[guid] = list->second.generation;
        }
    }
    if (out.characters.empty())
        return std::nullopt;
    ++m_counters.loads;
    return out;
}

void Contacts::loaded(msg::ContactsLoad const& asked, msg::ContactsLoaded const& reply, std::vector<Guid>& ready)
{
    ++m_counters.loaded;
    std::unordered_set<Guid> answered;
    for (auto const& list : reply.lists)
    {
        auto const loading = m_loading.find(list.character);
        auto const held = m_lists.find(list.character);
        if (loading == m_loading.end() || held == m_lists.end())
            continue; // not asked, or gone meanwhile
        answered.insert(list.character);
        auto& mine = held->second;
        if (loading->second != mine.generation)
        {
            // A write was answered while this load was on its way: the list read may be older than it.
            ++m_counters.stale;
            m_loading.erase(loading);
            m_want.insert(list.character);
            continue;
        }
        m_loading.erase(loading);
        unindex(list.character, mine);
        mine.rows.clear();
        mine.friends = 0;
        mine.ignores = 0;
        for (auto const& row : list.contacts)
            set_row(list.character, mine, row);
        ++m_counters.lists;
        if (!mine.loaded)
        {
            mine.loaded = true;
            ready.push_back(list.character);
        }
    }
    // Asked and not answered (the read failed for them): asked again.
    for (auto const guid : asked.characters)
    {
        if (answered.contains(guid))
            continue;
        if (m_loading.erase(guid) > 0 && m_lists.contains(guid))
            m_want.insert(guid);
    }
}

void Contacts::failed(msg::ContactsLoad const& asked, Clock::time_point now)
{
    ++m_counters.failed;
    for (auto const guid : asked.characters)
    {
        if (m_loading.erase(guid) > 0 && m_lists.contains(guid))
            m_want.insert(guid);
    }
    m_retry_at = now + m_limits.retry;
}

void Contacts::written(Guid holder, msg::StoredContact const& row)
{
    auto const it = m_lists.find(holder);
    if (it == m_lists.end())
        return;
    auto& list = it->second;
    ++list.generation;
    ++m_counters.written;
    set_row(holder, list, row);
}

std::vector<Guid> Contacts::gone(msg::ContactGone const& gone)
{
    ++m_counters.gone;
    std::vector<Guid> changed;
    for (auto const holder : gone.holders)
    {
        auto const it = m_lists.find(holder);
        if (it == m_lists.end())
            continue;
        auto& list = it->second;
        auto const row = list.rows.find(gone.character);
        if (row == list.rows.end())
            continue;
        ++list.generation;
        auto updated = row->second;
        if (gone.reason == msg::ContactGoneReason::deleted)
            updated.flags = 0;
        else
            updated.name = gone.name;
        set_row(holder, list, updated);
        changed.push_back(holder);
    }
    // A deleted character's own list, if it were held (it is not in the world: never, normally).
    if (gone.reason == msg::ContactGoneReason::deleted)
        offline(gone.character);
    return changed;
}

Contacts::List const* Contacts::list(Guid holder) const
{
    auto const it = m_lists.find(holder);
    return it == m_lists.end() ? nullptr : &it->second;
}

bool Contacts::ignores(Guid receiver, Guid sender) const
{
    auto const it = m_lists.find(receiver);
    if (it == m_lists.end() || it->second.ignores == 0)
        return false;
    auto const row = it->second.rows.find(sender);
    return row != it->second.rows.end() && (row->second.flags & msg::contact_flag::ignored) != 0;
}

std::vector<Guid> Contacts::friend_of(Guid guid) const
{
    auto const it = m_friend_of.find(guid);
    if (it == m_friend_of.end())
        return {};
    std::vector<Guid> out{it->second.begin(), it->second.end()};
    std::ranges::sort(out);
    return out;
}

void Contacts::set_row(Guid holder, List& list, msg::StoredContact const& row)
{
    auto const old = list.rows.find(row.guid);
    std::uint8_t const before = old == list.rows.end() ? 0 : old->second.flags;
    auto const was_friend = (before & msg::contact_flag::friend_) != 0;
    auto const is_friend = (row.flags & msg::contact_flag::friend_) != 0;
    list.friends += is_friend ? (was_friend ? 0 : 1) : 0;
    list.friends -= !is_friend && was_friend ? 1 : 0;
    auto const was_ignored = (before & msg::contact_flag::ignored) != 0;
    auto const is_ignored = (row.flags & msg::contact_flag::ignored) != 0;
    list.ignores += is_ignored ? (was_ignored ? 0 : 1) : 0;
    list.ignores -= !is_ignored && was_ignored ? 1 : 0;
    if (is_friend && !was_friend)
        m_friend_of[row.guid].insert(holder);
    else if (!is_friend && was_friend)
    {
        if (auto const index = m_friend_of.find(row.guid); index != m_friend_of.end())
        {
            index->second.erase(holder);
            if (index->second.empty())
                m_friend_of.erase(index);
        }
    }
    if (row.flags == 0)
    {
        if (old != list.rows.end())
            list.rows.erase(old);
        return;
    }
    list.rows[row.guid] = row;
}

void Contacts::unindex(Guid holder, List const& list)
{
    for (auto const& [guid, row] : list.rows)
    {
        if ((row.flags & msg::contact_flag::friend_) == 0)
            continue;
        if (auto const index = m_friend_of.find(guid); index != m_friend_of.end())
        {
            index->second.erase(holder);
            if (index->second.empty())
                m_friend_of.erase(index);
        }
    }
}

} // namespace cm::social
