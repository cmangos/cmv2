// SPDX-License-Identifier: MIT
#include "map/world/Bodies.h"

#include "game/client/packets/Death.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <chrono>

namespace cm::map::world
{

using client::Field;
namespace flag = client::corpse_flag;

namespace
{

constexpr std::uint32_t object_corpse = 0x01 | 0x80; // OBJECT_FIELD_TYPE
constexpr std::uint32_t hides_its_helm = 0x0400;     // PLAYER_FLAGS
constexpr std::uint32_t hides_its_cloak = 0x0800;
constexpr std::uint16_t slots = 19;

using Row = link::msg::gen::CharacterCorpseRow;

MapKey key_of(Row const& row)
{
    return {.map = static_cast<std::uint32_t>(row.map_id), .copy = 0};
}

std::uint64_t guid_of(Row const& row)
{
    return client::corpse_guid(static_cast<std::uint32_t>(row.corpse_id));
}

// As its player looks.
Fields fields_of(MapCopy const& m, entt::entity owner, Row const& row)
{
    auto const& character = m.registry().get<Character>(owner);
    auto const& who = character.identity;
    auto const& looks = who.appearance;
    Fields f;
    f.set_guid(Field::OBJECT_FIELD_GUID, guid_of(row));
    f.set(Field::OBJECT_FIELD_TYPE, object_corpse);
    auto const& shared = m.shared(); // the official servers of 3.3 tell 1, those before that of the display: a tauren's, a gnome's
    auto const display = shared.tables->shapes(shared.version).of(m.get(owner, Field::UNIT_FIELD_NATIVEDISPLAYID)).display;
    f.set_float(Field::OBJECT_FIELD_SCALE_X, client::since(link::Expansion::wotlk) ? 1.0F : display);
    f.set_guid(Field::CORPSE_FIELD_OWNER, who.guid);
    f.set_float(Field::CORPSE_FIELD_FACING, static_cast<float>(row.orientation)); // these four before 3.3.5a
    f.set_float(Field::CORPSE_FIELD_POS_X, static_cast<float>(row.pos_x));
    f.set_float(Field::CORPSE_FIELD_POS_Y, static_cast<float>(row.pos_y));
    f.set_float(Field::CORPSE_FIELD_POS_Z, static_cast<float>(row.pos_z));
    f.set(Field::CORPSE_FIELD_DISPLAY_ID, m.get(owner, Field::UNIT_FIELD_NATIVEDISPLAYID));
    for (auto const& worn : character.rows.character_outfit)
        if (worn.equip_slot >= 0 && worn.equip_slot < slots)
            f.set(Field::CORPSE_FIELD_ITEM, (static_cast<std::uint32_t>(worn.display_id) & 0x00FFFFFFU) | std::uint32_t{static_cast<std::uint8_t>(worn.inventory_type)} << 24U,
                static_cast<std::uint16_t>(worn.equip_slot));
    f.set(Field::CORPSE_FIELD_BYTES_1, std::uint32_t{who.race} << 8U | std::uint32_t{who.gender} << 16U | std::uint32_t{looks.skin} << 24U);
    f.set(Field::CORPSE_FIELD_BYTES_2, std::uint32_t{looks.face} | std::uint32_t{looks.hair_style} << 8U | std::uint32_t{looks.hair_colour} << 16U |
                                           std::uint32_t{looks.facial_hair} << 24U);
    f.set(Field::CORPSE_FIELD_GUILD, m.get(owner, Field::PLAYER_GUILDID));
    auto const flags = m.get(owner, Field::PLAYER_FLAGS);
    f.set(Field::CORPSE_FIELD_FLAGS, ((flags & hides_its_helm) != 0 ? flag::no_helm : 0U) | ((flags & hides_its_cloak) != 0 ? flag::no_cloak : 0U));
    return f;
}

void put(MapCopy& on, MapCopy const& m, entt::entity owner, Row const& row)
{
    if (on.find(guid_of(row)) != entt::null)
        return;
    auto const body = on.add(guid_of(row),
        {static_cast<float>(row.pos_x), static_cast<float>(row.pos_y), static_cast<float>(row.pos_z), static_cast<float>(row.orientation)}, fields_of(m, owner, row));
    on.told(body); // whoever sees it next is told all of it
    on.registry().emplace<Corpse>(body, Corpse{.owner = static_cast<Guid>(m.ref(owner).guid), .side = m.registry().get<Player>(owner).side});
}

// Off the list; the map where it lies, if there is one, and what lies there.
std::pair<MapCopy*, entt::entity> unlist(MapCopy& m, entt::entity owner, Row const& row)
{
    auto& shared = m.shared();
    auto const at = shared.bodies.lying.find(key_of(row).map);
    if (at == shared.bodies.lying.end())
        return {nullptr, entt::null};
    at->second.erase(static_cast<Guid>(m.ref(owner).guid));
    if (at->second.empty())
        shared.bodies.lying.erase(at);
    auto const map = shared.maps.find(key_of(row));
    return map == shared.maps.end() ? std::pair<MapCopy*, entt::entity>{nullptr, entt::null} : std::pair{map->second.get(), map->second->find(guid_of(row))};
}

void rot(MapCopy& m, entt::entity body, Deadline const& /*deadline*/)
{
    m.remove(body);
}

} // namespace

void lay_body(MapCopy& m, entt::entity owner)
{
    auto const& row = m.registry().get<Character>(owner).rows.character_corpse;
    if (!row)
        return;
    auto& shared = m.shared();
    shared.bodies.lying[key_of(*row).map].insert(static_cast<Guid>(m.ref(owner).guid));
    if (auto const at = shared.maps.find(key_of(*row)); at != shared.maps.end())
        put(*at->second, m, owner, *row);
}

void lay_bodies(MapCopy& m)
{
    auto const& shared = m.shared();
    auto const at = shared.bodies.lying.find(m.key().map);
    if (m.key().copy != 0 || at == shared.bodies.lying.end())
        return;
    for (auto const guid : at->second)
    {
        auto const& from = *shared.players.at(guid);
        auto const owner = from.find(guid);
        put(m, from, owner, from.registry().get<Character>(owner).rows.character_corpse.value());
    }
}

void leave_bones(MapCopy& m, entt::entity owner)
{
    auto& row = m.registry().get<Character>(owner).rows.character_corpse;
    if (!row)
        return;
    if (auto const [map, body] = unlist(m, owner, *row); body != entt::null)
    {
        map->registry().get<Corpse>(body).bones = true;
        map->set(body, Field::CORPSE_FIELD_FLAGS, map->get(body, Field::CORPSE_FIELD_FLAGS) | flag::bones, m.by(owner));
        map->later(m.now() + time_of(m, rules::Rule::death_bones_time), body, &rot);
    }
    row.reset();
}

void take_body(MapCopy& m, entt::entity owner)
{
    auto const& row = m.registry().get<Character>(owner).rows.character_corpse;
    if (!row)
        return;
    if (auto const [map, body] = unlist(m, owner, *row); body != entt::null)
        map->remove(body);
}

} // namespace cm::map::world
