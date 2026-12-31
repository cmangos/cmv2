// SPDX-License-Identifier: MIT
#include "game/spells/Immunities.h"

#include "game/spells/Attributes.h"

#include <algorithm>

namespace cm::spells
{

namespace
{

constexpr std::uint32_t through_most_schools = 0x00010000; // Spell::attributes_ex
constexpr std::uint32_t refused_when_immune = 0x00200000;  // attributes_ex_b
constexpr std::uint32_t whole_or_not = 0x00000800;         // attributes_ex_d

namespace aura
{
constexpr std::uint16_t to_effect = 37;
constexpr std::uint16_t to_aura = 38;
constexpr std::uint16_t to_school = 39;
constexpr std::uint16_t to_damage = 40;
constexpr std::uint16_t to_dispel_type = 41;
constexpr std::uint16_t to_mechanic = 77;
constexpr std::uint16_t to_mechanics = 147;
constexpr std::uint16_t to_school_auras = 267;
} // namespace aura

constexpr std::uint32_t bit(std::uint32_t mechanic) noexcept
{
    return mechanic != 0 && mechanic < 32 ? 1U << mechanic : 0;
}
constexpr std::uint8_t mechanic_banished = 18;
constexpr std::uint32_t shields = bit(13) | bit(mechanic_banished) | bit(25) | bit(29); // frozen (1.12.1's Ice Block), banished, the two of the paladins
// Charmed, disoriented, afraid, rooted, pacified, asleep, slowed, stunned, frozen, knocked out, polymorphed, banished, shackled, turned, horrified, dazed,
// sapped. Not: silenced, disarmed, bleeding.
constexpr std::uint32_t all_that_holds = bit(1) | bit(2) | bit(5) | bit(7) | bit(8) | bit(10) | bit(11) | bit(12) | bit(13) | bit(14) | bit(17) |
                                         bit(mechanic_banished) | bit(20) | bit(23) | bit(24) | bit(27) | bit(30);

bool has(std::uint32_t mask, std::uint32_t bits) noexcept
{
    return (mask & bits) != 0;
}
bool is_there(std::uint8_t effects, std::size_t i) noexcept
{
    return (effects >> i & 1U) != 0;
}

struct Against // one effect of an immunity
{
    std::uint16_t kind = 0;
    std::uint32_t what = 0;
};
Against against(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    return {spell.effect_aura[effect], static_cast<std::uint32_t>(spell.effect_misc_value[effect])};
}
std::uint32_t mechanics_of(Against const& it) noexcept
{
    if (it.kind == aura::to_mechanic)
        return bit(it.what);
    // Its value names a list the clients do not have: no bits of it are the mechanics (measured, 3.x: 1,733 refuses 76 fears and 79 stuns it has no bit for,
    // and lets through 38 silences it has one for). Of the players' spells only this one is known: Bladestorm.
    constexpr std::uint32_t whirling = 1733;
    constexpr std::uint32_t gripped = 6;
    constexpr std::uint32_t pacified = 8;
    return it.kind == aura::to_mechanics && it.what == whirling ? (all_that_holds & ~bit(pacified)) | bit(gripped) : 0;
}
// A trinket: charmed is all its row says.
bool frees_of_all(gamedata::Spell const& spell) noexcept
{
    return spell.effect_aura[0] == aura::to_mechanic && spell.effect_misc_value[0] == 1 && spell.effect_aura[1] == 0 && spell.effect_aura[2] == 0;
}

// The immunities to a school have no hold on it.
bool goes_through_schools(gamedata::Spell const& spell, gamedata::Spell const& immunity) noexcept
{
    if (has(spell.attributes_ex_b, attribute_ex_b::no_school_immunities))
        return true;
    return has(spell.attributes_ex, through_most_schools) && !has(shields, bit(immunity.mechanic));
}

bool does_damage(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    switch (spell.effect[effect])
    {
    case 2:  // damage
    case 7:  // of the world
    case 9:  // of health it takes
    case 17: // of the weapon, in its four ways
    case 31:
    case 58:
    case 121: return true;
    default: break;
    }
    switch (spell.effect_aura[effect])
    {
    case 3:  // every few seconds
    case 53: // the health it takes
    case 64: // the mana
    case 89: return true; // a part of its health
    default: return false;
    }
}

// Of the whole spell.
bool stops_all(Against const& it, Immunity const& immunity, Coming const& coming) noexcept
{
    auto const& spell = coming.spell;
    switch (it.kind)
    {
    case aura::to_school:
        return (coming.harmful || immunity.harmful) && has(it.what, schools_of(spell)) && !goes_through_schools(spell, *immunity.spell);
    case aura::to_dispel_type: return it.what != 0 && it.what == spell.dispel_type;
    default: return has(mechanics_of(it), bit(spell.mechanic));
    }
}
// Of one effect.
bool stops_one(Against const& it, Immunity const& immunity, Coming const& coming, std::size_t i) noexcept
{
    auto const& spell = coming.spell;
    switch (it.kind)
    {
    case aura::to_effect: return it.what == spell.effect[i];
    case aura::to_aura: return spell.effect_aura[i] != 0 && it.what == spell.effect_aura[i];
    case aura::to_damage: return does_damage(spell, i) && has(it.what, schools_of(spell)) && !goes_through_schools(spell, *immunity.spell);
    case aura::to_school_auras:
        return coming.harmful && spell.effect_aura[i] != 0 && has(it.what, schools_of(spell)) && !goes_through_schools(spell, *immunity.spell);
    default: return has(mechanics_of(it), bit(spell.effect_mechanic[i]));
    }
}

} // namespace

bool gives_immunity(std::uint16_t aura) noexcept
{
    switch (aura)
    {
    case aura::to_effect:
    case aura::to_aura:
    case aura::to_school:
    case aura::to_damage:
    case aura::to_dispel_type:
    case aura::to_mechanic:
    case aura::to_mechanics:
    case aura::to_school_auras: return true;
    default: return false;
    }
}

Stopped stopped(std::span<Immunity const> immunities, Coming const& coming) noexcept
{
    auto const& spell = coming.spell;
    std::uint8_t all = 0;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
        if (is_there(coming.effects, i) && spell.effect[i] != 0)
            all = static_cast<std::uint8_t>(all | 1U << i);
    if (all == 0 || has(spell.attributes, attribute::no_immunities))
        return {};
    Stopped const whole{.whole = true, .effects = all};
    std::uint8_t out = 0;
    for (auto const& immunity : immunities)
    {
        auto const it = against(*immunity.spell, immunity.effect);
        if (stops_all(it, immunity, coming))
            return whole;
        for (std::size_t i = 0; i < spell.effect.size(); ++i)
            if (is_there(all, i) && stops_one(it, immunity, coming, i))
                out = static_cast<std::uint8_t>(out | 1U << i);
    }
    if (out == all || (out != 0 && has(spell.attributes_ex_d, whole_or_not)))
        return whole;
    return {.whole = false, .effects = out};
}

bool immune_to_damage(std::span<Immunity const> immunities, std::uint8_t schools, gamedata::Spell const* by) noexcept
{
    if (by != nullptr && has(by->attributes, attribute::no_immunities))
        return false;
    return std::ranges::any_of(immunities, [&](Immunity const& immunity) {
        auto const it = against(*immunity.spell, immunity.effect);
        return (it.kind == aura::to_school || it.kind == aura::to_damage) && has(it.what, schools) &&
               (by == nullptr || !goes_through_schools(*by, *immunity.spell));
    });
}

bool rids_of(gamedata::Spell const& comes, gamedata::Spell const& there, std::uint8_t effects) noexcept
{
    if (!has(comes.attributes_ex, attribute_ex::immunity_purges) || has(there.attributes, attribute::no_immunities))
        return false;
    std::uint32_t its_mechanics = bit(there.mechanic);
    for (std::size_t i = 0; i < there.effect.size(); ++i)
        if (is_there(effects, i))
            its_mechanics |= bit(there.effect_mechanic[i]);
    if (frees_of_all(comes) && has(all_that_holds, its_mechanics))
        return true;
    for (std::size_t i = 0; i < comes.effect.size(); ++i)
    {
        auto const it = against(comes, i);
        switch (it.kind)
        {
        case aura::to_aura:
            for (std::size_t j = 0; j < there.effect_aura.size(); ++j)
                if (is_there(effects, j) && it.what != 0 && it.what == there.effect_aura[j])
                    return true;
            break;
        case aura::to_school:
        case aura::to_school_auras:
            if (!has(there.attributes_ex_b, attribute_ex_b::no_school_immunities) && has(it.what, schools_of(there)))
                return true;
            break;
        case aura::to_dispel_type:
            if (it.what != 0 && it.what == there.dispel_type)
                return true;
            break;
        default:
            if (has(mechanics_of(it), its_mechanics))
                return true;
            break;
        }
    }
    return false;
}

bool fails_when_immune(gamedata::Spell const& spell) noexcept
{
    return has(spell.attributes_ex_b, refused_when_immune);
}

} // namespace cm::spells
