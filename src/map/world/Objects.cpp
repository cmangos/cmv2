// SPDX-License-Identifier: MIT
#include "map/world/Objects.h"

#include "map/world/Book.h"
#include "map/world/Effects.h"
#include "map/world/Mail.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Subjects.h"
#include "map/world/Transports.h"

#include <array>
#include <bit>
#include <cmath>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

constexpr std::uint64_t object_guid_high = 0xF110;
constexpr std::uint32_t last_number = 0xFFFFFF; // of its GUID: three bytes, after the three of its kind

struct Numbers // of a map
{
    std::uint32_t last = 0;
};

std::uint64_t new_guid(MapCopy& m, std::uint32_t entry)
{
    auto& numbers = m.registry().ctx().emplace<Numbers>();
    for (;;)
    {
        numbers.last = numbers.last >= last_number ? 1 : numbers.last + 1;
        auto const guid = object_guid_high << 48U | std::uint64_t{entry} << 24U | numbers.last;
        if (m.find(guid) == entt::null)
            return guid;
    }
}

// Its client asks once for each kind, and shows no name until it is answered.
void on_question(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = client::read_object_query(packet.body);
    if (!asked)
        return;
    client::ObjectAnswer answer{.entry = asked->entry & 0x7FFFFFFFU, .known = false, .type = 0, .display = 0, .name = {}, .icon = {}, .opening = {}, .closing = {}};
    if (auto const flag = duel_flag(m); asked->entry == flag.entry)
    {
        answer.known = true;
        answer.type = flag.type;
        answer.display = flag.display;
        answer.name = flag.name;
    }
    else if (auto const box = mailbox_kind(m); asked->entry == box.entry)
    {
        answer.known = true;
        answer.type = box.type;
        answer.display = box.display;
        answer.name = box.name;
    }
    else if (auto ship = ship_answer(m.shared(), asked->entry))
        answer = std::move(*ship);
    if (auto const body = client::write_object_query_response(answer))
        m.send(who, Opcode::SMSG_GAMEOBJECT_QUERY_RESPONSE, *body);
}

} // namespace

ObjectKind duel_flag(MapCopy const& m)
{
    constexpr std::uint32_t asks_for_a_duel = 7266;
    ObjectKind out{.entry = 21680, .type = 16, .display = static_cast<std::uint32_t>(m.shared().game.of(rules::Rule::duel_flag_display)), .name = "Duel Flag"};
    if (auto const* const spell = spell_of(m, asks_for_a_duel)) // not without the client's data
        for (std::size_t i = 0; i < spell->effect.size(); ++i)
            if (auto const entry = spell->effect_misc_value.at(i); spell->effect.at(i) == spell_effect::duel && entry > 0 && entry <= 0xFFFFFF) // what a GUID holds
                out.entry = static_cast<std::uint32_t>(entry);
    return out;
}

entt::entity set_object(MapCopy& m, ObjectKind const& kind, Place const& at, entt::entity maker)
{
    client::PlacedObject placed;
    placed.guid = new_guid(m, kind.entry);
    placed.appears = true;
    placed.x = at.x;
    placed.y = at.y;
    placed.z = at.z;
    placed.orientation = std::remainder(at.orientation, 6.2831853F);
    placed.rotation = {.x = 0, .y = 0, .z = std::sin(placed.orientation / 2), .w = std::cos(placed.orientation / 2)};
    client::ObjectLook const look{.entry = kind.entry, .display = kind.display, .scale = 1, .flags = 0,
        .faction = kind.faction != 0 ? kind.faction : m.get(maker, Field::UNIT_FIELD_FACTIONTEMPLATE),
        .level = m.get(maker, Field::UNIT_FIELD_LEVEL) + 1, .type = kind.type};
    Fields fields;
    fields.take(client::object_values(placed, look).all());
    if (kind.faction == 0)
        fields.set_guid(Field::OBJECT_FIELD_CREATED_BY, m.ref(maker).guid);
    auto const object = m.add(placed.guid, at, std::move(fields));
    m.told(object); // whoever sees it is told all of it
    m.registry().emplace<Object>(object, Object{.placed = placed, .type = kind.type});
    return object;
}

bool an_object_hides(MapCopy const& m, terrain::Vec const& from, terrain::Vec const& to)
{
    auto const* const models = m.shared().tables->objects(m.shared().version);
    if (models == nullptr)
        return false;
    bool const in_bytes = m.shared().version == link::Expansion::wotlk;
    // Few are there for now. Once the world has its own, those around have to be found by their place.
    for (auto const [object, its] : m.registry().view<Object const>().each())
    {
        auto const look = models->display(m.get(object, Field::GAMEOBJECT_DISPLAYID));
        if (!look || look->model == terrain::unknown)
            continue;
        auto const state = static_cast<std::uint8_t>(m.get(object, in_bytes ? Field::GAMEOBJECT_BYTES_1 : Field::GAMEOBJECT_STATE)); // the first of the bytes
        bool const building = models->model(look->model).building();
        if (!hides_the_sight(its.type, state, building))
            continue;
        auto const& at = its.placed;
        terrain::Placement there{.where = {at.x, at.y, at.z}, .box = {}};
        if (building) // its client stands it straight, at its own size
            there.turned = {0, 0, std::sin(at.orientation / 2), std::cos(at.orientation / 2)};
        else
        {
            there.turned = {at.rotation.x, at.rotation.y, at.rotation.z, at.rotation.w};
            there.scale = std::bit_cast<float>(m.get(object, Field::OBJECT_FIELD_SCALE_X));
        }
        if (models->hides(*look, there, from, to))
            return true;
    }
    return false;
}

void play_its_end(MapCopy& m, entt::entity object)
{
    auto const guid = m.ref(object).guid;
    m.send(watchers(m, object, false), Opcode::SMSG_GAMEOBJECT_DESPAWN_ANIM, client::write_object_guid(guid));
}

void objects(Subjects& to)
{
    to.packet(Opcode::CMSG_GAMEOBJECT_QUERY, &on_question);
}

} // namespace cm::map::world
