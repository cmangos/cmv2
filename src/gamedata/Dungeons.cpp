// SPDX-License-Identifier: MIT
#include "gamedata/Dungeons.h"

#include "gamedata/ClientData.h"

#include <algorithm>
#include <map>
#include <utility>

namespace cm::gamedata
{

namespace
{

constexpr std::uint32_t account_expansion = 2; // every account has all of the game
constexpr std::uint32_t holiday_flag = 0x4;

struct DungeonRow
{
    std::uint32_t id = 0;
    std::uint8_t min_level = 0;
    std::uint8_t max_level = 0;
    std::int32_t map = 0; // -1: a zone's
    std::uint8_t difficulty = 0;
    std::uint32_t flags = 0;
    std::uint32_t type = 0;
    std::uint32_t group = 0;

    static constexpr auto table()
    {
        return describe("dbc_lfg_dungeons", column<&DungeonRow::min_level>("MinLevel"), column<&DungeonRow::max_level>("MaxLevel"),
            column<&DungeonRow::map>("MapID").nullable(), column<&DungeonRow::difficulty>("Difficulty").nullable(), column<&DungeonRow::flags>("Flags").nullable(),
            column<&DungeonRow::type>("TypeID"), column<&DungeonRow::group>("Group_ID").nullable());
    }
};

// The levels of a dungeon for the accounts of one expansion, where they are not the usual ones.
struct LevelsRow
{
    std::uint32_t id = 0;
    std::uint32_t dungeon = 0;
    std::uint32_t expansion = 0;
    std::uint8_t min_level = 0;
    std::uint8_t max_level = 0;

    static constexpr auto table()
    {
        return describe("dbc_lfg_dungeon_expansion", column<&LevelsRow::dungeon>("Lfg_ID"), column<&LevelsRow::expansion>("Expansion_level"),
            column<&LevelsRow::min_level>("Hard_level_min"), column<&LevelsRow::max_level>("Hard_level_max"));
    }
};

} // namespace

Dungeons::Dungeons(std::vector<Dungeon> dungeons) : m_all(std::move(dungeons))
{
    std::ranges::sort(m_all, {}, &Dungeon::id);
    if (m_all.size() > max_dungeons)
        m_all.resize(max_dungeons);
}

cm::expected<Dungeons, std::string> Dungeons::read(std::filesystem::path const& client_data)
{
    auto client = ClientData::open(client_data, link::Expansion::wotlk);
    if (!client)
        return cm::unexpected(client.error());
    auto const rows = client->read<DungeonRow>();
    auto const levels = client->read<LevelsRow>();
    if (!rows || !levels)
        return cm::unexpected(rows ? levels.error() : rows.error());
    std::map<std::uint32_t, LevelsRow const*> others;
    for (auto const& row : levels->rows())
        if (row.expansion == account_expansion)
            others[row.dungeon] = &row;
    std::vector<Dungeon> out;
    for (auto const& row : rows->rows())
    {
        auto const type = static_cast<Type>(row.type);
        if (type != Type::dungeon && type != Type::raid && type != Type::heroic && type != Type::random)
            continue; // a zone
        auto const other = others.find(row.id);
        out.push_back({.id = row.id,
            .type = type,
            .map = static_cast<std::uint32_t>(std::max(row.map, 0)),
            .difficulty = row.difficulty,
            .min_level = other != others.end() ? other->second->min_level : row.min_level,
            .max_level = other != others.end() ? other->second->max_level : row.max_level,
            .holiday = (row.flags & holiday_flag) != 0,
            .group = row.group});
    }
    if (out.empty())
        return cm::unexpected("the client's data have no dungeon for its finder");
    return Dungeons{std::move(out)};
}

std::optional<std::size_t> Dungeons::place(std::uint32_t id) const
{
    auto const at = std::ranges::lower_bound(m_all, id, {}, &Dungeon::id);
    return at != m_all.end() && at->id == id ? std::optional{static_cast<std::size_t>(at - m_all.begin())} : std::nullopt;
}

std::optional<std::size_t> Dungeons::place_of_slot(std::uint32_t slot) const
{
    auto const at = place(slot & 0xFFFFFFU);
    return at && m_all[*at].slot() == slot ? at : std::nullopt;
}

DungeonSet Dungeons::stands_for(std::size_t place) const
{
    DungeonSet out;
    auto const& one = m_all.at(place);
    if (one.type != Type::random)
        return out.set(place);
    for (std::size_t i = 0; i < m_all.size(); ++i)
        if (m_all[i].single() && !m_all[i].holiday && m_all[i].group == one.group)
            out.set(i);
    return out;
}

Dungeons::Lock Dungeons::lock(Dungeon const& dungeon, std::uint8_t level) noexcept
{
    if (level < dungeon.min_level)
        return Lock::level_too_low;
    if (level > dungeon.max_level)
        return Lock::level_too_high;
    return dungeon.holiday ? Lock::out_of_season : Lock::none;
}

DungeonSet Dungeons::open_to(std::uint8_t level) const
{
    DungeonSet out;
    for (std::size_t i = 0; i < m_all.size(); ++i)
        if (lock(m_all[i], level) == Lock::none)
            out.set(i);
    return out;
}

} // namespace cm::gamedata
