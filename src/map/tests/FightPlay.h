// SPDX-License-Identifier: MIT
// Two whose duel has begun, with 1000 of health each, and what the three of them are told of it.
#pragma once

#include "map/tests/DuelPlay.h"

#include "game/client/packets/Combat.h"
#include "map/world/Blows.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"

namespace cm::map::test
{

class Fight : public Two
{
public:
    explicit Fight(Expansion given, std::uint8_t first_level = 10) : Two(given, first_level)
    {
        for (Guid const one : {1, 2})
            for (auto const spell : {id::sleep, id::mud_too, id::lesser_heal, id::hearthstone, id::evocation, id::bandage, id::with_blood, id::steady})
                world::learn(map(one), entity(one), spell);
        fight();
        set_health(1, 1000);
        set_health(2, 1000);
        turn();
        told.clear();
    }
    void set_health(Guid who, std::uint32_t health) { map(who).set(entity(who), Field::UNIT_FIELD_HEALTH, health, {}); }
    [[nodiscard]] std::uint32_t health(Guid who) { return field(who, Field::UNIT_FIELD_HEALTH); }
    [[nodiscard]] bool in_combat(Guid who) { return world::in_combat(map(who), entity(who)); }
    static world::Hit fire(std::uint32_t damage) { return {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = damage}; }
    static world::Hit tick(std::uint32_t damage) { return {.kind = world::Hit::Kind::tick, .spell = id::renew, .schools = 4, .damage = damage}; }
    world::Taken strike(Guid by, Guid on, world::Hit const& hit, world::Journal const& journal = {})
    {
        return world::strike(map(on), {.by = by == 0 ? entt::entity{entt::null} : entity(by), .on = entity(on), .hit = hit}, journal);
    }
    [[nodiscard]] std::vector<client::SpellDamage> damages(Guid who) const
    {
        std::vector<client::SpellDamage> out;
        for (auto const& body : heard(who, Opcode::SMSG_SPELLNONMELEEDAMAGELOG))
            out.push_back(client::read_spell_damage(body).value());
        return out;
    }
    // What it was told, in its order: of these only. "health 1": an update that says so of 2.
    [[nodiscard]] std::string story(Guid who) const
    {
        std::string out;
        auto const position = client::slot(Field::UNIT_FIELD_HEALTH)->position;
        for (auto const& one : told)
        {
            if (one.session != 100 + who)
                continue;
            std::string word;
            if (one.opcode == Opcode::SMSG_UPDATE_OBJECT)
            {
                if (auto const update = client::read_values_update(one.body); update && update->guid == 2 && position < update->set.size() && update->set[position])
                    word = std::format("health {}", update->values[position]);
            }
            else if (one.opcode == Opcode::SMSG_DUEL_COMPLETE || one.opcode == Opcode::SMSG_CANCEL_COMBAT || one.opcode == Opcode::SMSG_SPELL_GO ||
                     one.opcode == Opcode::SMSG_SPELLNONMELEEDAMAGELOG || one.opcode == Opcode::SMSG_GAMEOBJECT_DESPAWN_ANIM || one.opcode == Opcode::SMSG_DUEL_WINNER ||
                     one.opcode == Opcode::SMSG_SPELLBREAKLOG || one.opcode == Opcode::SMSG_AURA_UPDATE || one.opcode == Opcode::SMSG_SPELL_DELAYED)
                word = client::to_string(one.opcode).substr(5);
            if (!word.empty())
                out += (out.empty() ? "" : ", ") + word;
        }
        return out;
    }
};

} // namespace cm::map::test
