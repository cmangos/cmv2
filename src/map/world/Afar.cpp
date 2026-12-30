// SPDX-License-Identifier: MIT
#include "map/world/Afar.h"

#include "game/client/Languages.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cm::map
{

using client::Field;
using client::Opcode;

// As its own client would say it: the clients make the same bits of a player they see. Where the fight between players is marked changed
// with 3.3.5a.
std::uint16_t member_status(Fields const& fields)
{
    namespace is = link::msg::member_status;
    namespace flag = world::player_flag;
    auto const flags = fields.get(Field::PLAYER_FLAGS);
    bool pvp = false;
    bool ffa_pvp = false;
    if (client::since(link::Expansion::wotlk))
    {
        auto const marks = fields.get(Field::UNIT_FIELD_BYTES_2) >> 8U;
        pvp = (marks & 0x01U) != 0;
        ffa_pvp = (marks & 0x04U) != 0;
    }
    else
    {
        pvp = (fields.get(Field::UNIT_FIELD_FLAGS) & 0x1000U) != 0;
        ffa_pvp = (flags & 0x80U) != 0;
    }
    std::uint16_t out = is::online;
    auto const add = [&out](bool there, std::uint16_t bit) { out = static_cast<std::uint16_t>(there ? out | bit : out); };
    add(pvp, is::pvp);
    add(ffa_pvp, is::ffa_pvp);
    add((flags & flag::ghost) != 0, is::ghost);
    add((flags & flag::ghost) == 0 && fields.get(Field::UNIT_FIELD_HEALTH) == 0, is::dead);
    add((flags & flag::afk) != 0, is::afk);
    add((flags & flag::dnd) != 0, is::dnd);
    return out;
}

namespace world
{

namespace
{

struct Grouped // as the social service says
{
    std::uint32_t group = 0; // 0: none
};

} // namespace

namespace
{

std::uint8_t level_of(MapCopy const& m, entt::entity who)
{
    return static_cast<std::uint8_t>(std::clamp<std::int64_t>(m.registry().get<Character>(who).progress.level, 1, 255));
}

void on_low_level_raids(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (packet.body.size() != 1)
        return;
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    m.set(who, Field::PLAYER_FLAGS, packet.body[0] != 0 ? flags | player_flag::low_level_raids : flags & ~player_flag::low_level_raids, m.by(who));
    changed(m, who);
}

} // namespace

void changed(MapCopy const& m, entt::entity who)
{
    if (auto const& tell = m.shared().handlers.changed)
        tell(static_cast<Guid>(m.ref(who).guid));
}

link::msg::GameFacts facts(MapCopy const& m, entt::entity who)
{
    auto const& r = m.registry();
    auto const& player = r.get<Player>(who);
    auto const& identity = r.get<Character>(who).identity;
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    link::msg::GameFacts out;
    out.name = identity.name;
    out.race = identity.race;
    out.class_id = identity.class_id;
    out.gender = identity.gender;
    out.faction = player.side;
    out.map = m.key().map;
    out.zone = player.zone;
    out.level = level_of(m, who);
    out.afk = (flags & player_flag::afk) != 0;
    out.dnd = (flags & player_flag::dnd) != 0;
    if (out.afk || out.dnd)
        out.away_message = r.get<Away>(who).text;
    out.low_level_raids = client::since(link::Expansion::wotlk) && (flags & player_flag::low_level_raids) != 0;
    for (std::size_t i = 0; i < client::languages.size(); ++i)
        if ((player.languages >> i & 1U) != 0 && client::languages[i].id != client::language_universal && client::languages[i].id != client::language_addon)
            out.languages.push_back(client::languages[i].id);
    return out;
}

World::Afar afar_of(MapCopy const& m, entt::entity who)
{
    namespace stat = link::msg::member_stat;
    World::Afar out;
    auto& stats = out.stats;
    stats.mask = stat::status | stat::health | stat::max_health | stat::power_type | stat::power | stat::max_power | stat::level | stat::zone | stat::position;
    stats.status = member_status(m.fields(who));
    stats.health = m.get(who, Field::UNIT_FIELD_HEALTH);
    stats.max_health = m.get(who, Field::UNIT_FIELD_MAXHEALTH);
    stats.power_type = static_cast<std::uint8_t>(m.get(who, Field::UNIT_FIELD_BYTES_0) >> 24U);
    using Pair = std::pair<Field, Field>;
    auto const [power, max_power] = stats.power_type == 1   ? Pair{Field::UNIT_FIELD_POWER2, Field::UNIT_FIELD_MAXPOWER2}
                                    : stats.power_type == 3 ? Pair{Field::UNIT_FIELD_POWER4, Field::UNIT_FIELD_MAXPOWER4}
                                    : stats.power_type == 6 ? Pair{Field::UNIT_FIELD_POWER7, Field::UNIT_FIELD_MAXPOWER7}
                                                            : Pair{Field::UNIT_FIELD_POWER1, Field::UNIT_FIELD_MAXPOWER1};
    stats.power = m.get(who, power);
    stats.max_power = m.get(who, max_power);
    stats.level = level_of(m, who);
    stats.zone = m.registry().get<Player>(who).zone;
    stats.x = std::round(m.place(who).x); // the clients know no better
    stats.y = std::round(m.place(who).y);
    for (auto const& one : m.registry().get<Seen>(who).by) // by players: they alone have a client
        out.seen_by.push_back(static_cast<Guid>(one.guid));
    return out;
}

void set_guild(MapCopy& m, entt::entity who, std::uint32_t guild, std::uint8_t rank)
{
    m.set(who, Field::PLAYER_GUILDID, guild, {});
    m.set(who, Field::PLAYER_GUILDRANK, rank, {});
}

void set_group(MapCopy& m, entt::entity who, std::uint32_t group, bool leads)
{
    if (std::exchange(m.registry().get_or_emplace<Grouped>(who).group, group) != group)
        m.look_again(who); // it sees some ghosts, or no more
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    m.set(who, Field::PLAYER_FLAGS, leads ? flags | player_flag::leads_a_group : flags & ~player_flag::leads_a_group, {});
}

bool same_group(MapCopy const& m, entt::entity a, entt::entity b)
{
    auto const* const its = m.registry().try_get<Grouped>(a);
    auto const* const other = m.registry().try_get<Grouped>(b);
    return its != nullptr && other != nullptr && its->group != 0 && its->group == other->group;
}

void afar(Subjects& to)
{
    to.carries<Grouped>();
    to.packet(Opcode::CMSG_LOW_LEVEL_RAID, &on_low_level_raids);
    to.packet(Opcode::CMSG_LOW_LEVEL_RAID_USER, &on_low_level_raids);
}

} // namespace world
} // namespace cm::map
