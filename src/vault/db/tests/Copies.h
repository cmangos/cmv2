// SPDX-License-Identifier: MIT
// What somebody who holds a copy of a group, or of a guild, makes of the changes he is told: his copy must stay what the disk says.
#pragma once

#include <cm/link/msg/SocialStore.h>

#include <algorithm>
#include <vector>

namespace cm::vault::test
{

namespace msg = link::msg;

inline void apply(msg::GroupMirror& held, msg::GroupChanged const& one)
{
    held.version = one.version;
    auto const it = std::ranges::find(held.members, one.character, &msg::GroupMember::character);
    switch (one.change)
    {
    case msg::GroupChange::joined: held.members.push_back({one.character, one.subgroup, one.flags, one.name}); break;
    case msg::GroupChange::left: held.members.erase(it); break;
    case msg::GroupChange::leader: held.leader = one.character; break;
    case msg::GroupChange::member:
        it->subgroup = one.subgroup;
        it->flags = one.flags;
        break;
    case msg::GroupChange::raid: held.raid = one.raid; break;
    case msg::GroupChange::disbanded: held.members.clear(); break;
    case msg::GroupChange::loot:
        held.loot_method = one.loot_method;
        held.loot_threshold = one.loot_threshold;
        held.looter = one.character;
        break;
    case msg::GroupChange::difficulty:
        held.dungeon_difficulty = one.dungeon_difficulty;
        held.raid_difficulty = one.raid_difficulty;
        break;
    case msg::GroupChange::renamed: it->name = one.name; break;
    }
}

inline void apply(msg::GuildMirror& held, msg::GuildChanged const& one)
{
    held.version = one.version;
    auto const it = std::ranges::find(held.members, one.character, &msg::GuildMember::character);
    switch (one.change)
    {
    case msg::GuildChange::joined: held.members.push_back(one.member); break;
    case msg::GuildChange::left: held.members.erase(it); break;
    case msg::GuildChange::member_rank: it->rank = one.rank; break;
    case msg::GuildChange::rank_rights:
        if (one.rank == held.ranks.size())
            held.ranks.emplace_back();
        held.ranks[one.rank] = {.rank = one.rank, .rights = one.rights, .name = one.text};
        break;
    case msg::GuildChange::rank_removed: held.ranks.pop_back(); break;
    case msg::GuildChange::leader: held.leader = one.character; break;
    case msg::GuildChange::disbanded: held.members.clear(); break;
    case msg::GuildChange::motd: held.motd = one.text; break;
    case msg::GuildChange::info: held.info = one.text; break;
    case msg::GuildChange::public_note: it->public_note = one.text; break;
    case msg::GuildChange::officer_note: it->officer_note = one.text; break;
    case msg::GuildChange::rank_bank: break; // there is none
    case msg::GuildChange::renamed: it->name = one.text; break;
    }
}

// All of them, each at the version that follows; nothing otherwise.
template <class Copy, class Change>
Copy follow(Copy held, std::vector<Change> const& told)
{
    for (auto const& one : told)
    {
        if (one.version != held.version + 1)
            return {};
        apply(held, one);
    }
    return held;
}

} // namespace cm::vault::test
