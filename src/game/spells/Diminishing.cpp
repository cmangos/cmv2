// SPDX-License-Identifier: MIT
#include "game/spells/Diminishing.h"

#include "game/spells/Attributes.h"

#include <algorithm>
#include <array>

namespace cm::spells
{

namespace
{

using link::Expansion;
using Group = DiminishingGroup;

namespace mechanic
{
constexpr std::uint8_t charmed = 1;
constexpr std::uint8_t disarmed = 3;
constexpr std::uint8_t afraid = 5;
constexpr std::uint8_t rooted = 7;
constexpr std::uint8_t silenced = 9;
constexpr std::uint8_t asleep = 10;
constexpr std::uint8_t stunned = 12;
constexpr std::uint8_t frozen = 13;
constexpr std::uint8_t knocked_out = 14;
constexpr std::uint8_t polymorphed = 17;
constexpr std::uint8_t banished = 18;
constexpr std::uint8_t shackled = 20;
constexpr std::uint8_t turned = 23;
constexpr std::uint8_t horrified = 24;
constexpr std::uint8_t sapped = 30;
} // namespace mechanic

namespace aura
{
constexpr std::uint16_t confused = 5;
constexpr std::uint16_t taunted = 11;
constexpr std::uint16_t stunned = 12;
constexpr std::uint16_t slowed = 33;
} // namespace aura

// Spell::spell_class_set
namespace family
{
constexpr std::uint8_t none = 0;
constexpr std::uint8_t festive = 1; // costumes, snowballs: nothing of them wears out
constexpr std::uint8_t mage = 3;
constexpr std::uint8_t warrior = 4;
constexpr std::uint8_t warlock = 5;
constexpr std::uint8_t priest = 6;
constexpr std::uint8_t druid = 7;
constexpr std::uint8_t rogue = 8;
constexpr std::uint8_t hunter = 9;
constexpr std::uint8_t paladin = 10;
constexpr std::uint8_t death_knight = 15;
} // namespace family

constexpr std::uint32_t intimidation = 24394; // of a hunter's pet: chosen, though an aura casts it
constexpr std::uint32_t feral_charge = 45334; // its root never wears out (3.x: 0 of 700)

// Every mechanic of the spell and of its effects, a bit each.
std::uint32_t mechanics_of(gamedata::Spell const& spell) noexcept
{
    std::uint32_t out = 1U << (spell.mechanic & 31U);
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
        if (spell.effect[i] != 0)
            out |= 1U << (spell.effect_mechanic[i] & 31U);
    return out & ~1U;
}
template <class... T>
constexpr std::uint32_t any(T... of) noexcept
{
    return ((1U << of) | ...);
}

struct Row
{
    std::uint32_t mechanics = 0;
    Group group{};
    Group by_chance{};
};
template <std::size_t N>
Group first_of(std::array<Row, N> const& rows, std::uint32_t mechanics, bool by_chance) noexcept
{
    auto const* const row = std::ranges::find_if(rows, [&](Row const& one) { return (one.mechanics & mechanics) != 0; });
    if (row == rows.end())
        return Group::none;
    return by_chance ? row->by_chance : row->group;
}
constexpr Row row(std::uint32_t mechanics, Group group) noexcept
{
    return {mechanics, group, group};
}

Group in_vanilla(gamedata::Spell const& spell, std::uint32_t mechanics, bool by_chance) noexcept
{
    auto const bits = spell.spell_class_mask[0];
    if (spell.spell_class_set == family::rogue && (bits & 0x200000) != 0)
        return Group::kidney_shot;
    if (spell.spell_class_set == family::rogue && (bits & 0x1000000) != 0)
        return Group::blind;
    if (spell.spell_class_set == family::warlock && (bits & 0x80000000) != 0 && spell.mechanic == mechanic::afraid)
        return Group::warlock_fear;
    static constexpr std::array rows{
        Row{any(mechanic::stunned), Group::stun, Group::chance_stun},
        row(any(mechanic::asleep), Group::sleep),
        row(any(mechanic::polymorphed), Group::polymorph),
        Row{any(mechanic::rooted), Group::root, Group::chance_root},
        row(any(mechanic::afraid), Group::fear),
        row(any(mechanic::charmed), Group::charm),
        row(any(mechanic::silenced), Group::silence),
        row(any(mechanic::disarmed), Group::disarm),
        row(any(mechanic::frozen), Group::frozen),
        row(any(mechanic::knocked_out, mechanic::sapped), Group::incapacitated),
        row(any(mechanic::banished), Group::banish),
        row(any(mechanic::horrified), Group::horror),
    };
    return first_of(rows, mechanics, by_chance);
}

Group in_tbc(gamedata::Spell const& spell, std::uint32_t mechanics, bool by_chance) noexcept
{
    auto const bits = spell.spell_class_mask[0];
    auto const more_bits = spell.spell_class_mask[1];
    switch (spell.spell_class_set)
    {
    case family::none:
        if (spell.mechanic == mechanic::turned)
            return Group::none;
        if (spell.id == intimidation)
            return Group::stun;
        break;
    case family::festive: return Group::none;
    case family::mage:
        if ((bits & 0x800000) != 0 && has_aura(spell, aura::confused))
            return Group::dragons_breath;
        break;
    case family::warrior:
        if ((bits & 0x2) != 0) // Hamstring
            return Group::limited;
        break;
    case family::warlock:
        if ((bits & 0x40000000) != 0 && has_aura(spell, aura::stunned)) // Seduction
            return Group::fear;
        break;
    case family::druid:
        if ((more_bits & 0x20) != 0) // Cyclone
            return Group::blind;
        if (spell.id == feral_charge)
            return Group::none;
        if ((bits & 0x200) != 0) // Entangling Roots, those of Nature's Grasp too
            return Group::root;
        break;
    case family::rogue:
        if ((bits & 0x200000) != 0)
            return Group::kidney_shot;
        if ((bits & 0x1000000) != 0)
            return Group::blind;
        break;
    case family::hunter:
        if ((bits & 0x40000) != 0 && has_aura(spell, aura::confused)) // seen: 4 s, then 2
            return Group::scatter;
        break;
    case family::paladin:
        if ((more_bits & 0x4000) != 0) // Turn Evil
            return Group::fear;
        break;
    default: break;
    }
    static constexpr std::array rows{
        Row{any(mechanic::stunned), Group::stun, Group::chance_stun},
        row(any(mechanic::asleep), Group::sleep),
        row(any(mechanic::knocked_out, mechanic::sapped, mechanic::polymorphed), Group::incapacitated),
        Row{any(mechanic::rooted), Group::root, Group::chance_root},
        row(any(mechanic::afraid), Group::fear),
        row(any(mechanic::charmed), Group::charm),
        row(any(mechanic::disarmed), Group::disarm),
        row(any(mechanic::frozen), Group::frozen),
        row(any(mechanic::banished), Group::banish),
        row(any(mechanic::horrified), Group::horror),
    };
    return first_of(rows, mechanics, by_chance);
}

bool is_wyvern_sting(gamedata::Spell const& spell) noexcept
{
    return spell.spell_class_set == family::hunter && spell.spell_icon == 1721;
}

Group in_wotlk(gamedata::Spell const& spell, std::uint32_t mechanics, bool by_chance) noexcept
{
    if (has_aura(spell, aura::taunted))
        return Group::taunt;
    auto const bits = spell.spell_class_mask[0];
    auto const more_bits = spell.spell_class_mask[1];
    switch (spell.spell_class_set)
    {
    case family::none:
        if (spell.mechanic == mechanic::turned)
            return Group::none;
        if (spell.id == intimidation)
            return Group::stun;
        break;
    case family::festive: return Group::none;
    case family::mage:
        if (spell.spell_icon == 1548 && has_aura(spell, aura::confused)) // Dragon's Breath: not with Polymorph
            return Group::scatter;
        break;
    case family::warrior:
        if ((bits & 0x1000000) != 0) // the stun of Charge: with nothing, not even itself (3.x: one half in 5,100)
            return Group::none;
        if ((bits & 0x2) != 0)
            return Group::limited;
        break;
    case family::warlock:
        if ((bits & 0x80000000) != 0) // Curse of Tongues
            return Group::limited;
        break;
    case family::priest:
        if (spell.spell_icon == 27) // Shackle Undead
            return Group::incapacitated;
        break;
    case family::druid:
        if ((more_bits & 0x20) != 0)
            return Group::cyclone;
        if ((bits & 0x20000) != 0 && has_aura(spell, aura::stunned))
            return Group::ambush;
        if (spell.id == feral_charge)
            return Group::none;
        if ((bits & 0x400) != 0) // Faerie Fire
            return Group::limited;
        break;
    case family::rogue:
        if ((bits & 0x1000000) != 0)
            return Group::fear;
        if ((bits & 0x400) != 0 && has_aura(spell, aura::stunned))
            return Group::ambush;
        if (spell.spell_icon == 163 && has_aura(spell, aura::slowed)) // Crippling Poison
            return Group::limited;
        break;
    case family::hunter:
        if ((bits & 0x40000) != 0 && has_aura(spell, aura::confused)) // not with the traps (0 of 20), nor Wyvern Sting (1 of 35)
            return Group::scatter;
        if ((spell.spell_icon == 180 || is_wyvern_sting(spell)) && has_aura(spell, aura::stunned))
            return Group::incapacitated;
        break;
    case family::paladin:
        if ((bits & 0x100000) != 0) // Judgement of Justice
            return Group::limited;
        break;
    case family::death_knight:
        if (spell.spell_icon == 2797 && has_aura(spell, aura::stunned)) // Hungering Cold
            return Group::incapacitated;
        break;
    default: break;
    }
    static constexpr std::array rows{
        Row{any(mechanic::stunned, mechanic::shackled), Group::stun, Group::chance_stun},
        row(any(mechanic::frozen, mechanic::asleep), Group::sleep),
        row(any(mechanic::knocked_out, mechanic::sapped, mechanic::polymorphed), Group::incapacitated),
        Row{any(mechanic::rooted), Group::root, Group::chance_root},
        row(any(mechanic::afraid, mechanic::charmed, mechanic::turned), Group::fear),
        row(any(mechanic::silenced), Group::silence),
        row(any(mechanic::disarmed), Group::disarm),
        row(any(mechanic::banished), Group::banish),
        row(any(mechanic::horrified), Group::horror),
    };
    return first_of(rows, mechanics, by_chance);
}

} // namespace

DiminishingGroup diminishing_group(Expansion version, gamedata::Spell const& spell, bool by_chance) noexcept
{
    if (std::ranges::all_of(spell.effect_aura, [](auto one) { return one == 0; }))
        return Group::none;
    auto const mechanics = mechanics_of(spell);
    if (version >= Expansion::wotlk)
        return in_wotlk(spell, mechanics, by_chance);
    return version >= Expansion::tbc ? in_tbc(spell, mechanics, by_chance) : in_vanilla(spell, mechanics, by_chance);
}

bool wears_out(Expansion version, DiminishingGroup group, bool between_players) noexcept
{
    switch (group)
    {
    case Group::none:
    case Group::limited: return false;
    case Group::stun:
    case Group::chance_stun:
    case Group::kidney_shot:
    case Group::cyclone:
    case Group::taunt: return true;
    case Group::blind: return between_players || version < Expansion::wotlk;
    default: return between_players;
    }
}

std::optional<std::uint32_t> most_between_players(Expansion version, gamedata::Spell const& spell, DiminishingGroup group, DiminishingTimes const& times) noexcept
{
    if (version < Expansion::tbc)
        return std::nullopt;
    switch (group)
    {
    case Group::none:
    case Group::silence:
    case Group::disarm:
    case Group::horror:
    case Group::taunt: return std::nullopt;
    default: break;
    }
    constexpr std::uint32_t shorter = 6000;
    constexpr std::uint32_t longer = 40000;
    if (version >= Expansion::wotlk)
    {
        bool const repentance = spell.spell_class_set == family::paladin && (spell.spell_class_mask[0] & 0x4) != 0;
        if (group == Group::banish || repentance || is_wyvern_sting(spell))
            return std::min(shorter, times.most_ms);
        if (group == Group::limited && spell.spell_class_set == family::druid) // Faerie Fire
            return std::max(longer, times.most_ms);
    }
    return times.most_ms;
}

std::uint32_t held_ms(Expansion version, gamedata::Spell const& spell, DiminishingGroup group, Lasting const& hold, DiminishingTimes const& times) noexcept
{
    double ms = hold.ms;
    if (hold.between_players)
        if (auto const most = most_between_players(version, spell, group, times))
            ms = std::min(ms, static_cast<double>(*most));
    ms *= std::clamp(100 - static_cast<double>(hold.shortened), 0.0, 1000.0) / 100;
    if (wears_out(version, group, hold.between_players))
    {
        static constexpr std::array usual{1.0, 0.5, 0.25};
        static constexpr std::array of_taunts{1.0, 0.65, 0.4225, 0.274625};
        auto const left = [&](auto const& shares) { return hold.before < shares.size() ? shares[hold.before] : 0.0; };
        ms *= group == Group::taunt ? left(of_taunts) : left(usual);
    }
    return static_cast<std::uint32_t>(ms);
}

bool Diminishing::forgotten(One const& one, std::uint64_t now_ms, DiminishingTimes const& times) noexcept
{
    return one.holding == 0 && now_ms >= one.since_ms + times.forgotten_ms;
}

std::uint8_t Diminishing::before(DiminishingGroup group, std::uint64_t now_ms, DiminishingTimes const& times) const noexcept
{
    auto const one = std::ranges::find(m_groups, group, &One::group);
    return one == m_groups.end() || forgotten(*one, now_ms, times) ? std::uint8_t{0} : one->count;
}

void Diminishing::began(DiminishingGroup group, std::uint64_t now_ms, DiminishingTimes const& times)
{
    if (group == Group::none || group == Group::limited)
        return;
    clean(now_ms, times);
    auto one = std::ranges::find(m_groups, group, &One::group);
    if (one == m_groups.end())
        one = m_groups.insert(one, One{.since_ms = now_ms, .group = group});
    constexpr std::uint8_t most = 255;
    one->count = std::min<std::uint8_t>(one->count, most - 1);
    ++one->count;
    one->holding = std::min<std::uint8_t>(one->holding, most - 1);
    ++one->holding;
}

void Diminishing::ended(DiminishingGroup group, std::uint64_t now_ms) noexcept
{
    auto const one = std::ranges::find(m_groups, group, &One::group);
    if (one == m_groups.end())
        return;
    if (one->holding > 0)
        --one->holding;
    one->since_ms = now_ms;
}

void Diminishing::clean(std::uint64_t now_ms, DiminishingTimes const& times) noexcept
{
    std::erase_if(m_groups, [&](One const& one) { return forgotten(one, now_ms, times); });
}

} // namespace cm::spells
