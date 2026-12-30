// SPDX-License-Identifier: MIT
#include "game/client/packets/Group.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace cm::client
{

namespace
{

constexpr std::uint8_t classic_assistant = 0x80;
constexpr std::uint8_t kind_raid = 0x02;       // 3.3.5a
constexpr std::uint8_t kind_dungeon = 0x0C;    // 3.3.5a
constexpr std::size_t max_group_string = 1024; // of what a client sends
constexpr std::uint8_t ask_icons = 0xFF;

template <class T>
std::optional<T> whole(bytes::Reader const& r, T value)
{
    return r.at_end() ? std::optional{std::move(value)} : std::nullopt;
}

// In 1.12.1 the subgroup and "it assists" are one byte.
std::uint8_t classic_place(GroupLine const& line) noexcept
{
    return static_cast<std::uint8_t>((line.subgroup & 0x7F) | ((line.flags & member_role::assistant) != 0 ? classic_assistant : 0));
}

void write_place(bytes::Writer& w, GroupLine const& line)
{
    if (before(Expansion::tbc))
        return w.u8(classic_place(line));
    w.u8(line.subgroup);
    w.u8(line.flags);
    if (since(Expansion::wotlk))
        w.u8(line.dungeon_roles);
}

std::uint16_t cut(std::uint32_t value) noexcept
{
    return static_cast<std::uint16_t>(std::min<std::uint32_t>(value, std::numeric_limits<std::uint16_t>::max()));
}

std::uint16_t place(float value) noexcept
{
    if (!std::isfinite(value))
        return 0;
    return static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(value, -32768.0F, 32767.0F)));
}

} // namespace

// ---- The list ----

std::vector<std::uint8_t> write_group_list(GroupList const& list, std::uint64_t self)
{
    GroupLine own;
    std::vector<GroupLine const*> others;
    for (auto const& line : list.members)
        if (line.guid == self)
            own = line;
        else if (others.size() < max_group_others)
            others.push_back(&line);
    bool const none = others.empty();
    bytes::Writer w{48 + others.size() * 32};
    bool const dungeon = since(Expansion::wotlk) && list.dungeon != 0 && !list.raid && !none;
    w.u8(dungeon ? kind_dungeon : !list.raid ? 0 : since(Expansion::wotlk) ? kind_raid : 1);
    if (since(Expansion::tbc) && before(Expansion::wotlk))
        w.u8(0); // not that of a battleground
    write_place(w, own);
    if (dungeon)
    {
        w.u8(0);
        w.u32(list.dungeon);
    }
    if (since(Expansion::tbc))
        w.u64(none ? 0 : list.group);
    if (since(Expansion::wotlk))
        w.u32(0);
    w.u32(static_cast<std::uint32_t>(others.size()));
    for (auto const* const line : others)
    {
        w.cstring(fit(first_string(line->name), max_character_name));
        w.u64(line->guid);
        w.u8(line->online ? 1 : 0);
        write_place(w, *line);
    }
    w.u64(none ? 0 : list.leader);
    if (none)
        return std::move(w).take();
    w.u8(list.loot_method);
    w.u64(list.looter);
    w.u8(list.loot_threshold);
    w.u8(since(Expansion::tbc) ? list.dungeon_difficulty : 0);
    if (since(Expansion::wotlk))
    {
        w.u8(list.raid_difficulty);
        w.u8(0);
    }
    return std::move(w).take();
}

cm::expected<ReadGroupList, std::string> read_group_list(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ReadGroupList out;
    auto const read_place = [&r](std::uint8_t& subgroup, std::uint8_t& flags, std::uint8_t& dungeon_roles) {
        subgroup = r.u8();
        if (before(Expansion::tbc))
        {
            flags = (subgroup & classic_assistant) != 0 ? member_role::assistant : 0;
            subgroup &= 0x7F;
            return;
        }
        flags = r.u8();
        if (since(Expansion::wotlk))
            dungeon_roles = r.u8();
    };
    auto const kind = r.u8();
    bool const dungeon = since(Expansion::wotlk) && kind == kind_dungeon;
    out.list.raid = kind != 0 && !dungeon;
    if (since(Expansion::tbc) && before(Expansion::wotlk))
        r.skip(1);
    read_place(out.subgroup, out.flags, out.dungeon_roles);
    if (dungeon)
    {
        r.skip(1);
        out.list.dungeon = r.u32();
    }
    if (since(Expansion::tbc))
        out.list.group = r.u64();
    if (since(Expansion::wotlk))
        r.skip(4);
    auto const count = r.u32();
    if (!r.ok() || count > max_group_others)
        return cm::unexpected(std::string{"SMSG_GROUP_LIST: too short, or too many members"});
    for (std::uint32_t i = 0; i < count; ++i)
    {
        auto& line = out.list.members.emplace_back();
        line.name = r.cstring(max_character_name);
        line.guid = r.u64();
        line.online = r.u8() != 0;
        read_place(line.subgroup, line.flags, line.dungeon_roles);
    }
    out.list.leader = r.u64();
    if (count != 0)
    {
        out.list.loot_method = r.u8();
        out.list.looter = r.u64();
        out.list.loot_threshold = r.u8();
        out.list.dungeon_difficulty = r.u8();
        if (since(Expansion::wotlk))
        {
            out.list.raid_difficulty = r.u8();
            r.skip(1);
        }
    }
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_GROUP_LIST: not as the client reads it"});
    return out;
}

// ---- The lines ----

std::vector<std::uint8_t> write_group_invite(std::string_view inviter, bool free)
{
    bytes::Writer w{32};
    if (since(Expansion::wotlk))
        w.u8(free ? 1 : 0);
    w.cstring(fit(first_string(inviter), max_character_name));
    if (since(Expansion::wotlk))
    {
        w.u32(0);
        w.u8(0);
        w.u32(0);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_group_name(std::string_view name)
{
    bytes::Writer w{32};
    w.cstring(fit(first_string(name), max_character_name));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_party_result(PartyOperation operation, std::string_view name, PartyResult result)
{
    // Since 2.4.3 one more comes third: "X is not in your instance".
    auto number = static_cast<std::uint32_t>(result);
    if (since(Expansion::tbc) && result >= PartyResult::party_full)
        ++number;
    if (result == PartyResult::raid_level)
        number = 25;
    bytes::Writer w{32};
    w.u32(static_cast<std::uint32_t>(operation));
    w.cstring(fit(first_string(name), max_character_name));
    w.u32(number);
    if (since(Expansion::wotlk))
        w.u32(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_member_stats(std::uint64_t guid, MemberStatsLine const& stats, bool full)
{
    std::uint32_t mask = 0;
    auto const say = [&mask](bool there, std::uint32_t bit) { mask |= there ? bit : 0; };
    say(stats.status.has_value(), 0x01);
    say(stats.health.has_value(), 0x02);
    say(stats.max_health.has_value(), 0x04);
    say(stats.power_type.has_value(), 0x08);
    say(stats.power.has_value(), 0x10);
    say(stats.max_power.has_value(), 0x20);
    say(stats.level.has_value(), 0x40);
    say(stats.zone.has_value(), 0x80);
    say(stats.position.has_value(), 0x100);

    bytes::Writer w{48};
    if (full && since(Expansion::wotlk))
        w.u8(0); // not an opponent of the arena
    std::vector<std::uint8_t> packed;
    write_packed_guid(packed, guid);
    w.bytes(packed);
    w.u32(mask);
    auto const health = [&w](std::uint32_t value) { since(Expansion::wotlk) ? w.u32(value) : w.u16(cut(value)); };
    if (stats.status)
        before(Expansion::tbc) ? w.u8(static_cast<std::uint8_t>(*stats.status & 0xFFU)) : w.u16(*stats.status);
    if (stats.health)
        health(*stats.health);
    if (stats.max_health)
        health(*stats.max_health);
    if (stats.power_type)
        w.u8(*stats.power_type);
    if (stats.power)
        w.u16(cut(*stats.power));
    if (stats.max_power)
        w.u16(cut(*stats.max_power));
    if (stats.level)
        w.u16(*stats.level);
    if (stats.zone)
        w.u16(cut(*stats.zone));
    if (stats.position)
    {
        w.u16(place(stats.position->x));
        w.u16(place(stats.position->y));
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_raid_icon(std::uint64_t setter, RaidIconSet const& set)
{
    bytes::Writer w{18};
    w.u8(0);
    if (since(Expansion::wotlk))
        w.u64(setter);
    w.u8(set.icon);
    w.u64(set.target);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_raid_icons(std::span<const RaidIconSet> icons)
{
    bytes::Writer w{1 + 8 * 9}; // there are eight; to an unknown size, GCC 14 sees a false error (Writer.h)
    w.u8(1);
    for (auto const& one : icons)
    {
        w.u8(one.icon);
        w.u64(one.target);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_ready_check(std::uint64_t asker)
{
    bytes::Writer w{8};
    if (since(Expansion::tbc))
        w.u64(asker);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_ready_answer(std::uint64_t who, bool ready)
{
    bytes::Writer w{9};
    w.u64(who);
    w.u8(ready ? 1 : 0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_roll(std::uint32_t min, std::uint32_t max, std::uint32_t number, std::uint64_t who)
{
    bytes::Writer w{20};
    w.u32(min);
    w.u32(max);
    w.u32(number);
    w.u64(who);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_minimap_ping(std::uint64_t who, float x, float y)
{
    bytes::Writer w{16};
    w.u64(who);
    w.f32(x);
    w.f32(y);
    return std::move(w).take();
}

// ---- What the client asks ----

std::optional<std::string_view> read_group_name(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const name = r.cstring(max_group_string);
    return r.ok() ? std::optional{name} : std::nullopt; // 3.3.5a: more follows
}

std::optional<std::uint64_t> read_group_guid(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    return r.ok() ? std::optional{guid} : std::nullopt; // likewise
}

std::string_view read_uninvite_reason(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    r.skip(8);
    auto const reason = since(Expansion::wotlk) ? r.cstring(max_group_string) : std::string_view{};
    return r.ok() ? reason : std::string_view{};
}

std::optional<LootRules> read_loot_rules(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    LootRules out;
    out.method = r.u32();
    out.looter = r.u64();
    out.threshold = r.u32();
    return whole(r, out);
}

std::optional<SubgroupChange> read_subgroup_change(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    SubgroupChange out;
    out.name = r.cstring(max_group_string);
    out.subgroup = r.u8();
    return whole(r, out);
}

std::optional<SubgroupSwap> read_subgroup_swap(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    SubgroupSwap out;
    out.first = r.cstring(max_group_string);
    out.second = r.cstring(max_group_string);
    return whole(r, out);
}

std::optional<RoleChange> read_assistant_change(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    RoleChange out;
    out.guid = r.u64();
    out.on = r.u8() != 0;
    return whole(r, out);
}

std::optional<RoleChange> read_party_assignment(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    RoleChange out;
    auto const role = r.u8();
    out.role = role == 0 ? member_role::main_tank : member_role::main_assist;
    out.on = r.u8() != 0;
    out.guid = r.u64();
    return role <= 1 ? whole(r, out) : std::nullopt;
}

std::optional<RaidIconRequest> read_raid_icon(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const icon = r.u8();
    if (icon == ask_icons)
        return whole(r, RaidIconRequest{});
    RaidIconSet set{.icon = icon, .target = 0};
    set.target = r.u64();
    return whole(r, RaidIconRequest{set});
}

std::optional<ReadyCheckRequest> read_ready_check(std::span<const std::uint8_t> body)
{
    if (body.empty())
        return ReadyCheckRequest{};
    bytes::Reader r{body};
    auto const ready = r.u8() != 0;
    return whole(r, ReadyCheckRequest{ready});
}

std::optional<RollRequest> read_roll(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    RollRequest out;
    out.min = r.u32();
    out.max = r.u32();
    return whole(r, out);
}

std::optional<MemberStatsLine::Position> read_minimap_ping(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MemberStatsLine::Position out;
    out.x = r.f32();
    out.y = r.f32();
    return std::isfinite(out.x) && std::isfinite(out.y) ? whole(r, out) : std::nullopt;
}

} // namespace cm::client
