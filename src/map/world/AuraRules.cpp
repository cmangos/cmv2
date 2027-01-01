// SPDX-License-Identifier: MIT
#include "map/world/AuraRules.h"

#include "game/spells/Formulas.h"
#include "game/spells/Immunities.h"
#include "game/stats/Sources.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace cm::map::world
{

namespace
{

struct FormPassives
{
    std::uint8_t form = 0;
    std::array<std::uint32_t, 2> spells{};
};
// Without what a talent adds. A spell that a version lacks is passed over.
constexpr std::array passives{
    FormPassives{1, {3025, 0}},       // cat
    FormPassives{2, {5420, 34123}},   // tree
    FormPassives{3, {5419, 0}},       // travel
    FormPassives{4, {5421, 0}},       // aquatic
    FormPassives{5, {1178, 21178}},   // bear
    FormPassives{8, {9635, 21178}},   // dire bear
    FormPassives{16, {67116, 0}},     // ghost wolf
    FormPassives{17, {21156, 0}},     // battle stance
    FormPassives{18, {7376, 0}},      // defensive stance
    FormPassives{19, {7381, 0}},      // berserker stance
    FormPassives{22, {54817, 54879}}, // metamorphosis
    FormPassives{27, {40122, 40121}}, // swift flight
    FormPassives{28, {49868, 71167}}, // shadow
    FormPassives{29, {33948, 34764}}, // flight
    FormPassives{31, {24905, 69366}}, // moonkin
};

struct Looks
{
    std::uint8_t form = 0;
    std::uint32_t model = 0;
    std::uint32_t of_a_tauren = 0; // 0: the same
};
constexpr std::array looks{
    Looks{1, 892, 8571},
    Looks{2, 864, 0},
    Looks{3, 632, 0},
    Looks{4, 2428, 0},
    Looks{5, 2281, 2289},
    Looks{8, 2281, 2289},
    Looks{16, 4613, 0},
    Looks{22, 25277, 0},
    Looks{27, 21243, 21244},
    Looks{29, 20857, 20872},
    Looks{31, 15374, 15375},
};
constexpr std::uint8_t tauren = 6;

// What a mage makes of others: the client names the creature, and not what it looks like.
constexpr std::array creatures{
    std::pair{16372U, 856U},   // a sheep
    std::pair{16371U, 16356U}, // a pig
    std::pair{16377U, 16359U}, // a turtle
    std::pair{16779U, 1060U},  // a cow
    std::pair{2914U, 1206U},   // a serpent
    std::pair{32570U, 28067U}, // a black cat
    std::pair{32789U, 328U},   // a rabbit
    std::pair{32822U, 22191U}, // a turkey
    std::pair{13321U, 6297U},  // a frog
};

constexpr std::uint8_t itself = 1; // Spell::implicit_target_a
constexpr std::uint8_t anyone = 25;
constexpr std::uint32_t is_debuff = 0x04000000; // Spell::attributes

constexpr bool is_for_enemies(std::uint8_t target) noexcept
{
    return target == 6 || target == 15 || target == 16 || target == 24 || target == 28 || target == 54 || target == 104;
}

bool effect_harms(gamedata::Spell const& spell, std::size_t i) noexcept
{
    auto const first = spell.implicit_target_a.at(i);
    return (harms_by_ticks(spell.effect_aura.at(i)) && first != itself) || is_for_enemies(first) || is_for_enemies(spell.implicit_target_b.at(i));
}

bool is_for_anyone(gamedata::Spell const& spell, std::size_t i) noexcept
{
    return spell.effect.at(i) != 0 && (spell.implicit_target_a.at(i) == anyone || spell.implicit_target_b.at(i) == anyone);
}

} // namespace

bool harms_by_ticks(std::uint16_t kind) noexcept
{
    return kind == aura_kind::harms || kind == aura_kind::harms_a_part || kind == aura_kind::drains;
}

bool puts_an_aura(std::uint8_t effect) noexcept
{
    // On a unit; then on a group, a raid, one's pet, friends, enemies, an owner, around who casts.
    return effect == 6 || effect == 35 || effect == 65 || effect == 119 || effect == 128 || effect == 129 || effect == 143;
}

std::uint8_t aura_effects(gamedata::Spell const& spell)
{
    std::uint8_t out = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if (spell.effect_aura.at(i) != 0 && puts_an_aura(spell.effect.at(i)))
            out = static_cast<std::uint8_t>(out | 1U << i);
    return out;
}

bool acts_on_who_has_it(std::uint8_t effect) noexcept
{
    return effect == 6 || effect == 35 || effect == 65 || effect == 128;
}

bool passive_is_shown(link::Expansion version, gamedata::Spell const& spell) noexcept
{
    return std::ranges::any_of(spell.effect, [&](std::uint8_t effect) {
        return version >= link::Expansion::wotlk ? effect != 6 && puts_an_aura(effect) : version < link::Expansion::tbc && effect == 35;
    });
}

bool is_handled(link::Expansion version, std::uint16_t aura) noexcept
{
    switch (aura)
    {
    case aura_kind::harms:
    case aura_kind::harms_a_part:
    case aura_kind::drains:
    case aura_kind::critical_ticks:
    case aura_kind::heals:
    case aura_kind::heals_a_part:
    case aura_kind::gives_a_part_of_mana:
    case aura_kind::gives_power:
    case aura_kind::faster:
    case aura_kind::slower:
    case aura_kind::form:
    case aura_kind::swims_faster:
    case aura_kind::absorbs:
    case aura_kind::absorbs_for_mana:
    case aura_kind::damage_taken:
    case aura_kind::damage_taken_from_it:
    case aura_kind::walks_on_water:
    case aura_kind::falls_slowly:
    case aura_kind::hovers:
    case aura_kind::falls_safely:
    case aura_kind::healing_taken:
    case aura_kind::modifies:
    case aura_kind::modifies_a_part:
    case aura_kind::stuns:
    case aura_kind::frightens:
    case aura_kind::confuses:
    case aura_kind::transforms:
    case aura_kind::roots:
    case aura_kind::silences:
    case aura_kind::pacifies:
    case aura_kind::pacifies_and_silences:
    case aura_kind::disarms:
    case aura_kind::disarms_other_hand:
    case aura_kind::disarms_ranged:
    case aura_kind::always_faster:
    case aura_kind::keeps_points:
    case aura_kind::also_faster: return true;
    default: break;
    }
    if (spells::gives_immunity(aura))
        return true;
    // An effect with something in all its bits, or it may add nothing for want of a school.
    std::vector<cm::stats::Contribution> lines;
    std::vector<cm::stats::SkillBonus> skills;
    cm::stats::AuraEffect effect{.type = aura, .misc = 1, .amount = 1};
    return cm::stats::aura_lines(version, effect, {}, lines) || cm::stats::raise_skill(effect, skills);
}

bool is_helpful(gamedata::Spell const& spell) noexcept
{
    if ((spell.attributes & is_debuff) != 0)
        return false;
    for (std::size_t i = 0; i < 3; ++i)
        if (effect_harms(spell, i))
            return false;
    return true;
}

bool harms(gamedata::Spell const& spell, bool an_enemy) noexcept
{
    if (!is_helpful(spell))
        return true;
    for (std::size_t i = 0; an_enemy && i < 3; ++i)
        if (is_for_anyone(spell, i))
            return true;
    return false;
}

bool aura_harms(gamedata::Spell const& spell, std::uint8_t effects, bool an_enemy) noexcept
{
    constexpr std::uint32_t passive = 0x40;
    if ((spell.attributes & is_debuff) != 0)
        return true;
    if ((spell.attributes & passive) != 0)
        return false;
    for (std::size_t i = 0; i < 3; ++i)
        if ((effects >> i & 1U) != 0 && (effect_harms(spell, i) || (an_enemy && is_for_anyone(spell, i))))
            return true;
    return false;
}

bool casts_nothing(gamedata::Spell const& spell, std::size_t effect)
{
    if (spell.effect.at(effect) == 0 || spell.effect_aura.at(effect) != aura_kind::triggers || spell.effect_trigger_spell.at(effect) != 0)
        return false;
    // An amount, or nothing else that it does: a script makes something of it.
    if (auto const holds = spells::amount(spell, effect, {}); holds.least != 0 || holds.most != 0)
        return false;
    for (std::size_t i = 0; i < 3; ++i)
        if (i != effect && spell.effect.at(i) != 0)
            return true;
    return false;
}

std::array<std::uint32_t, 2> passives_of_form(std::uint8_t form) noexcept
{
    auto const at = std::ranges::find(passives, form, &FormPassives::form);
    return at == passives.end() ? std::array<std::uint32_t, 2>{} : at->spells;
}

std::uint32_t looks_of_creature(std::uint32_t entry) noexcept
{
    auto const at = std::ranges::find(creatures, entry, &std::pair<std::uint32_t, std::uint32_t>::first);
    return at == creatures.end() ? 0 : at->second;
}

std::uint32_t looks_of_form(std::uint8_t form, std::uint8_t race) noexcept
{
    auto const at = std::ranges::find(looks, form, &Looks::form);
    if (at == looks.end())
        return 0;
    return race == tauren && at->of_a_tauren != 0 ? at->of_a_tauren : at->model;
}

std::optional<std::uint8_t> power_of_form(std::uint8_t form) noexcept
{
    switch (form)
    {
    case 1: return 3;         // a cat has energy
    case 5:
    case 8: return 1;         // a bear, rage
    default: return std::nullopt;
    }
}

std::uint8_t power_of_class(std::uint8_t class_id) noexcept
{
    switch (class_id)
    {
    case 1: return 1; // warrior: rage
    case 4: return 3; // rogue: energy
    case 6: return 6; // death knight: runic power
    default: return 0;
    }
}

} // namespace cm::map::world
