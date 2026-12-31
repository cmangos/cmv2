// SPDX-License-Identifier: MIT
// Auras that end when who has them moves, turns, stands up, casts a spell, or takes them away itself.
#include "game/client/packets/Spells.h"
#include "game/spells/Attributes.h"
#include "map/world/Aboard.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Emotes.h"
#include "map/world/Subjects.h"

#include <algorithm>

namespace cm::map::world
{

using client::Opcode;

namespace
{

constexpr std::uint8_t warrior = 1;
constexpr std::uint32_t ends_by_moving = spells::aura_interrupt::moving | spells::aura_interrupt::turning | spells::aura_interrupt::standing;

// One of its auras ends when it moves, turns or stands up.
struct Fragile
{
    Place from;
};

void on_cancel(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const id = client::read_cancel_spell(packet.body);
    auto const* const spell = id ? spell_of(m, *id) : nullptr;
    if (spell == nullptr || (spell->attributes & spells::attribute::not_cancelable) != 0)
        return;
    if (form_of(*spell) != 0 && m.registry().get<Character>(who).identity.class_id == warrior)
        return; // never without a stance
    std::vector<std::uint32_t> all;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (aura.spell == *id && aura.origin == Aura::Origin::cast && !aura.harmful)
            all.push_back(aura.id);
    for (auto const one : all)
        remove_aura(m, who, one);
    if (!all.empty())
        settle(m, who);
}

void look_at_the_fragile(MapCopy& m)
{
    std::vector<entt::entity> all; // to take one away may change who is among them
    for (auto const who : m.registry().view<Fragile>())
        all.push_back(who);
    for (auto const who : all)
    {
        auto const& from = m.registry().get<Fragile>(who).from;
        auto const here = footing(m, who);
        std::uint32_t did = 0;
        if (from.x != here.x || from.y != here.y || from.z != here.z)
            did |= spells::aura_interrupt::moving;
        if (from.orientation != here.orientation)
            did |= spells::aura_interrupt::turning;
        if (stand_state(m, who) == 0)
            did |= spells::aura_interrupt::standing;
        std::vector<std::uint32_t> out;
        for (auto const& aura : m.registry().get<Auras>(who).all)
            if (auto const* const spell = spell_of(m, aura.spell);
                aura.origin == Aura::Origin::cast && spell != nullptr && (spell->aura_interrupt_flags & did) != 0)
                out.push_back(aura.id);
        for (auto const id : out)
            remove_aura(m, who, id);
        if (!out.empty())
            settle(m, who);
    }
}

} // namespace

void end_by_an_action(MapCopy& m, entt::entity who, gamedata::Spell const& spell, std::uint32_t what)
{
    constexpr std::uint8_t stealth = 5; // Spell::dispel_type
    constexpr std::uint8_t invisibility = 6;
    auto const guid = m.ref(who).guid;
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
    {
        auto const* const its = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        if (its == nullptr || (its->aura_interrupt_flags & what) == 0 || (its->id == spell.id && aura.caster == guid) ||
            ((spell.attributes_ex & spells::attribute_ex::while_stealthed) != 0 && its->dispel_type == stealth) ||
            ((spell.attributes_ex_b & spells::attribute_ex_b::while_invisible) != 0 && its->dispel_type == invisibility))
            continue;
        out.push_back(aura.id);
    }
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

void mark_fragile(MapCopy& m, entt::entity who)
{
    bool const fragile = std::ranges::any_of(m.registry().get<Auras>(who).all, [&](Aura const& aura) {
        auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        return spell != nullptr && (spell->aura_interrupt_flags & ends_by_moving) != 0;
    });
    if (!fragile)
        m.registry().remove<Fragile>(who);
    else if (!m.registry().all_of<Fragile>(who))
        m.registry().emplace<Fragile>(who, footing(m, who));
}

void aura_breaks(Subjects& to)
{
    to.packet(Opcode::CMSG_CANCEL_AURA, &on_cancel);
    to.step(Step::act, &look_at_the_fragile);
}

} // namespace cm::map::world
