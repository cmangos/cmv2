// SPDX-License-Identifier: MIT
#include "game/client/packets/Queries.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

constexpr std::uint32_t unknown_mark = 0x8000'0000;

} // namespace

cm::expected<CreatureQuery, std::string> read_creature_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    CreatureQuery query;
    query.entry = r.u32();
    query.guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_CREATURE_QUERY: not 12 bytes"});
    return query;
}

std::vector<std::uint8_t> write_creature_query(CreatureQuery const& query)
{
    bytes::Writer w{12};
    w.u32(query.entry);
    w.u64(query.guid);
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_creature_query_response(CreatureAnswer const& a)
{
    if ((a.entry & unknown_mark) != 0)
        return cm::unexpected("SMSG_CREATURE_QUERY_RESPONSE: the entry " + std::to_string(a.entry) + " is too large");
    bytes::Writer w{100 + a.name.size() + a.subname.size() + a.icon.size()};
    if (!a.known)
    {
        w.u32(a.entry | unknown_mark);
        return std::move(w).take();
    }
    w.u32(a.entry);
    auto const most = max_name_text();
    w.cstring(fit(a.name, most));
    for (int i = 0; i < 3; ++i)
        w.u8(0);
    w.cstring(fit(a.subname, most));
    if (since(Expansion::tbc))
        w.cstring(fit(a.icon, most));
    w.u32(a.type_flags);
    w.u32(a.type);
    w.u32(a.family);
    w.u32(a.rank);
    if (since(Expansion::wotlk))
        for (auto const credit : a.kill_credits)
            w.u32(credit);
    else
    {
        w.u32(0);
        w.u32(a.pet_spells);
    }
    if (before(Expansion::tbc))
    {
        w.u32(a.displays[0]);
        w.u8(a.civilian ? 1 : 0);
        w.u8(a.racial_leader ? 1 : 0);
    }
    else
    {
        for (auto const display : a.displays)
            w.u32(display);
        w.f32(a.health_multiplier);
        w.f32(a.power_multiplier);
        w.u8(a.racial_leader ? 1 : 0);
    }
    if (since(Expansion::wotlk))
    {
        for (auto const item : a.quest_items)
            w.u32(item);
        w.u32(a.movement_info);
    }
    if (!w.ok())
        return cm::unexpected("SMSG_CREATURE_QUERY_RESPONSE: the names of " + std::to_string(a.entry) +
                              " cannot be written");
    return std::move(w).take();
}

cm::expected<CreatureAnswer, std::string> read_creature_query_response(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    CreatureAnswer a;
    a.entry = r.u32();
    if (r.ok() && (a.entry & unknown_mark) != 0)
    {
        a.entry &= ~unknown_mark;
        a.known = false;
        if (!r.at_end())
            return cm::unexpected(std::string{"SMSG_CREATURE_QUERY_RESPONSE: bytes after an unknown creature"});
        return a;
    }
    auto const longest_name = max_name_text();
    a.name = std::string{r.cstring(longest_name)};
    for (int i = 0; i < 3; ++i)
        r.cstring(longest_name);
    a.subname = std::string{r.cstring(longest_name)};
    if (since(Expansion::tbc))
        a.icon = std::string{r.cstring(longest_name)};
    a.type_flags = r.u32();
    a.type = r.u32();
    a.family = r.u32();
    a.rank = r.u32();
    if (since(Expansion::wotlk))
        for (auto& credit : a.kill_credits)
            credit = r.u32();
    else
    {
        r.u32();
        a.pet_spells = r.u32();
    }
    if (before(Expansion::tbc))
    {
        a.displays[0] = r.u32();
        a.civilian = r.u8() != 0;
        a.racial_leader = r.u8() != 0;
    }
    else
    {
        for (auto& display : a.displays)
            display = r.u32();
        a.health_multiplier = r.f32();
        a.power_multiplier = r.f32();
        a.racial_leader = r.u8() != 0;
    }
    if (since(Expansion::wotlk))
    {
        for (auto& item : a.quest_items)
            item = r.u32();
        a.movement_info = r.u32();
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_CREATURE_QUERY_RESPONSE: not as written"});
    return a;
}

} // namespace cm::client
