// SPDX-License-Identifier: MIT
#include "social/lfg/Queue.h"

#include <algorithm>
#include <array>
#include <numeric>
#include <string>
#include <tuple>

namespace cm::social
{

namespace
{

// Those chosen so far.
struct Chosen
{
    std::array<std::uint8_t, dungeon_party> roles{};
    std::size_t count = 0;
    gamedata::DungeonSet dungeons;
    std::uint8_t side = 0;
    bool formed = false;

    explicit Chosen(QueueEntry const& first) : dungeons(first.dungeons), side(first.side), formed(first.formed) { put(first); }

    // With this one: nothing, if they cannot be together.
    [[nodiscard]] std::optional<Chosen> with(QueueEntry const& other) const
    {
        if (count + other.members.size() > dungeon_party || other.side != side || (formed && other.formed) || (dungeons & other.dungeons).none())
            return std::nullopt;
        auto out = *this;
        out.dungeons &= other.dungeons;
        out.formed = formed || other.formed;
        out.put(other);
        std::array<std::uint8_t, dungeon_party> shared{};
        return share_out(std::span{out.roles}.first(out.count), shared) ? std::optional{out} : std::nullopt;
    }

private:
    void put(QueueEntry const& entry)
    {
        for (auto const& member : entry.members)
            if (count < dungeon_party)
                roles.at(count++) = member.roles;
    }
};

std::optional<std::uint32_t> mean(std::uint64_t sum, std::size_t count)
{
    return count == 0 ? std::nullopt : std::optional{static_cast<std::uint32_t>(sum / count)};
}

} // namespace

void DungeonQueue::add(QueueEntry entry, std::vector<EntryId> const& apart)
{
    take(entry.id);
    for (auto const other : apart)
        if (m_since.contains(other))
        {
            m_apart[entry.id].insert(other);
            m_apart[other].insert(entry.id);
        }
    m_since[entry.id] = entry.since;
    std::pair const key{entry.since, entry.id};
    m_entries.emplace(key, std::move(entry));
}

std::optional<QueueEntry> DungeonQueue::take(EntryId id)
{
    auto const since = m_since.find(id);
    if (since == m_since.end())
        return std::nullopt;
    auto node = m_entries.extract({since->second, id});
    m_since.erase(since);
    if (auto const it = m_apart.find(id); it != m_apart.end())
    {
        for (auto const other : it->second)
            if (auto const back = m_apart.find(other); back != m_apart.end() && back->second.erase(id) != 0 && back->second.empty())
                m_apart.erase(back);
        m_apart.erase(id);
    }
    return std::move(node.mapped());
}

QueueEntry const* DungeonQueue::find(EntryId id) const
{
    auto const since = m_since.find(id);
    return since == m_since.end() ? nullptr : &m_entries.at({since->second, id});
}

bool DungeonQueue::apart(EntryId a, EntryId b) const
{
    auto const it = m_apart.find(a);
    return it != m_apart.end() && it->second.contains(b);
}

std::vector<DungeonQueue::Row> DungeonQueue::rows() const
{
    std::vector<Row> out;
    out.reserve(m_entries.size());
    std::map<std::tuple<std::string, std::string, std::uint8_t, bool, EntryId>, std::size_t> kinds;
    for (auto const& [key, entry] : m_entries)
    {
        std::string roles;
        for (auto const& member : entry.members)
            roles += static_cast<char>('0' + (member.roles & dungeon_role::fight));
        std::ranges::sort(roles);
        // One that is apart from somebody is like no other.
        auto const alone = m_apart.contains(entry.id) ? entry.id : EntryId{0};
        out.push_back({&entry, kinds.try_emplace({std::move(roles), entry.dungeons.to_string(), entry.side, entry.formed, alone}, kinds.size()).first->second});
    }
    return out;
}

struct DungeonQueue::Search
{
    DungeonQueue const& queue;
    std::vector<Row> const& rows;
    std::size_t left; // steps
    std::vector<QueueEntry const*> party{};

    // Goes on with the entries from `next` on.
    bool complete(Chosen const& chosen, std::size_t next)
    {
        if (chosen.count == dungeon_party)
            return true;
        std::set<std::size_t> tried;
        for (auto i = next; i < rows.size(); ++i)
        {
            if (left == 0)
                return false;
            --left;
            auto const& [entry, kind] = rows[i];
            if (tried.contains(kind))
                continue;
            auto const with = chosen.with(*entry);
            if (with && std::ranges::none_of(party, [&](QueueEntry const* one) { return queue.apart(one->id, entry->id); }))
            {
                party.push_back(entry);
                if (complete(*with, i + 1))
                    return true;
                party.pop_back();
            }
            tried.insert(kind);
        }
        return false;
    }
};

std::optional<DungeonParty> DungeonQueue::find_party() const
{
    auto const all = rows();
    // For each side, the dungeons for which there is somebody for every role.
    std::map<std::uint8_t, gamedata::DungeonSet> possible;
    {
        struct Those
        {
            std::array<gamedata::DungeonSet, 3> role; // somebody would play it there
            std::array<std::uint32_t, gamedata::max_dungeons> players{};
        };
        std::map<std::uint8_t, Those> sides;
        for (auto const& [entry, kind] : all)
        {
            auto& its = sides[entry->side];
            for (auto const& member : entry->members)
                for (std::size_t i = 0; i < its.role.size(); ++i)
                    if ((member.roles & (dungeon_role::tank << i)) != 0)
                        its.role.at(i) |= entry->dungeons;
            for (std::size_t i = 0; i < gamedata::max_dungeons; ++i)
                if (entry->dungeons.test(i))
                    its.players.at(i) += static_cast<std::uint32_t>(entry->members.size());
        }
        for (auto const& [side, its] : sides)
        {
            auto& out = possible[side] = its.role[0] & its.role[1] & its.role[2];
            for (std::size_t i = 0; i < gamedata::max_dungeons; ++i)
                if (its.players.at(i) < dungeon_party)
                    out.reset(i);
        }
    }

    auto left = m_limits.steps;
    std::set<std::size_t> tried;
    for (std::size_t i = 0; i < all.size() && left > 0; ++i)
    {
        auto const& [entry, kind] = all[i];
        if (!tried.insert(kind).second || (entry->dungeons & possible.at(entry->side)).none())
            continue;
        auto const allowed = std::min(left, m_limits.steps_per_entry);
        Search search{.queue = *this, .rows = all, .left = allowed};
        search.party.push_back(entry);
        std::array<std::uint8_t, dungeon_party> shared{};
        Chosen const first{*entry};
        bool const found = share_out(std::span{first.roles}.first(first.count), shared) && search.complete(first, i + 1);
        left -= allowed - search.left;
        if (!found)
            continue;

        DungeonParty out;
        out.dungeons.set();
        std::vector<std::uint8_t> would_play;
        std::size_t largest = 1;
        for (auto const* const one : search.party)
        {
            out.entries.push_back(one->id);
            out.dungeons &= one->dungeons;
            for (auto const& member : one->members)
            {
                out.players.push_back({member.guid, one->id, 0});
                would_play.push_back(member.roles);
            }
            auto const weight = one->formed ? dungeon_party : one->members.size();
            if (weight > largest)
            {
                largest = weight;
                out.leader = one->members.front().guid;
            }
        }
        (void)share_out(would_play, shared);
        for (std::size_t p = 0; p < out.players.size(); ++p)
        {
            out.players[p].role = shared.at(p);
            if (out.leader == 0 && (would_play[p] & dungeon_role::leader) != 0)
                out.leader = out.players[p].guid;
        }
        if (out.leader == 0)
            out.leader = out.players.front().guid;
        std::ranges::stable_sort(out.players, {}, &DungeonParty::Player::role);
        return out;
    }
    return std::nullopt;
}

std::map<EntryId, RoleNeeds> DungeonQueue::needs() const
{
    auto const all = rows();
    std::map<std::size_t, RoleNeeds> known; // by kind
    std::map<EntryId, RoleNeeds> out;
    for (auto const& [entry, kind] : all)
    {
        auto const [at, is_new] = known.try_emplace(kind);
        if (is_new)
        {
            Chosen chosen{*entry};
            std::vector<QueueEntry const*> party{entry};
            for (auto const& [other, _] : all)
                if (chosen.count == dungeon_party)
                    break;
                else if (other != entry && std::ranges::none_of(party, [&](QueueEntry const* one) { return apart(one->id, other->id); }))
                    if (auto const with = chosen.with(*other))
                    {
                        chosen = *with;
                        party.push_back(other);
                    }
            std::array<std::uint8_t, dungeon_party> shared{};
            (void)share_out(std::span{chosen.roles}.first(chosen.count), shared);
            at->second = needs_of(std::span{shared}.first(chosen.count));
        }
        out[entry->id] = at->second;
    }
    return out;
}

void WaitTimes::add(std::uint32_t slot, std::uint8_t role, std::uint32_t seconds)
{
    auto& times = m_times[{slot, role}];
    times.push_back(seconds);
    if (times.size() > kept)
        times.pop_front();
}

WaitTimes::Known WaitTimes::of(std::uint32_t slot, std::uint8_t roles) const
{
    std::uint64_t sum = 0;
    std::size_t count = 0;
    auto const role = [&](std::uint8_t bit) -> std::optional<std::uint32_t> {
        auto const it = m_times.find({slot, bit});
        if (it == m_times.end())
            return std::nullopt;
        auto const its = std::accumulate(it->second.begin(), it->second.end(), std::uint64_t{0});
        sum += its;
        count += it->second.size();
        return mean(its, it->second.size());
    };
    Known out;
    out.tank = role(dungeon_role::tank);
    out.healer = role(dungeon_role::healer);
    out.damage = role(dungeon_role::damage);
    out.average = mean(sum, count);
    out.mine = (roles & dungeon_role::tank) != 0 ? out.tank : (roles & dungeon_role::healer) != 0 ? out.healer : out.damage;
    return out;
}

} // namespace cm::social
