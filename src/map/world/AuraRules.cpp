// SPDX-License-Identifier: MIT
#include "map/world/AuraRules.h"

#include "game/spells/Immunities.h"
#include "game/stats/Sources.h"

#include <algorithm>
#include <vector>

namespace cm::map::world
{

namespace
{

// Bits that too many spells of a family share to mean a line: a common one of the older clients.
constexpr std::uint32_t common_bit = 0x80000000;

// Of these, a caster has one at a time on someone: by the family and the bits of its spells.
struct OneAtATime
{
    std::uint8_t family = 0;
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
constexpr std::array one_at_a_time{
    OneAtATime{3, 0x12040000, 0},           // a mage's armours: frost and ice, mage, molten
    OneAtATime{5, 0, 0x20000020},           // a warlock's: demon, fel
    OneAtATime{9, 0x00380000, 0x00440000},  // a hunter's aspects
    OneAtATime{10, 0x11010102, 0},          // a paladin's blessings
    OneAtATime{11, 0x00000400, 0x00000020}, // a shaman's shields
};

bool among(gamedata::Spell const& spell, OneAtATime const& these) noexcept
{
    return spell.spell_class_set == these.family && ((spell.spell_class_mask[0] & these.first) != 0 || (spell.spell_class_mask[1] & these.second) != 0);
}

bool comes_back(gamedata::Spell const& spell) noexcept // every few seconds
{
    return std::ranges::any_of(spell.effect_aura, [](std::uint16_t kind) {
        return harms_by_ticks(kind) || kind == aura_kind::heals || kind == 23 || kind == aura_kind::gives_power || kind == 64;
    });
}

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
    case aura_kind::healing_taken:
    case aura_kind::modifies:
    case aura_kind::modifies_a_part:
    case aura_kind::always_faster:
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
    constexpr std::uint32_t is_debuff = 0x04000000;
    if ((spell.attributes & is_debuff) != 0)
        return false;
    constexpr std::uint8_t itself = 1;
    for (std::size_t i = 0; i < 3; ++i)
        if (harms_by_ticks(spell.effect_aura.at(i)) && spell.implicit_target_a.at(i) != itself)
            return false;
    // Cast on an enemy, it harms.
    return std::ranges::none_of(spell.implicit_target_a, [](std::uint8_t target) { return target == 6 || target == 15 || target == 16 || target == 24; });
}

bool same_line(gamedata::Spell const& a, gamedata::Spell const& b) noexcept
{
    if (a.id == b.id)
        return true;
    if (a.spell_class_set != b.spell_class_set)
        return false;
    bool const bits = ((a.spell_class_mask[0] & b.spell_class_mask[0] & ~common_bit) | (a.spell_class_mask[1] & b.spell_class_mask[1]) |
                          (a.spell_class_mask[2] & b.spell_class_mask[2])) != 0;
    if (!bits && (a.name.empty() || a.name != b.name))
        return false;
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t j = 0; j < 3; ++j)
            if (a.effect_aura.at(i) != 0 && a.effect_aura.at(i) == b.effect_aura.at(j) && a.effect_misc_value.at(i) == b.effect_misc_value.at(j))
                return true;
    return false;
}

bool takes_the_place(gamedata::Spell const& comes, gamedata::Spell const& there, bool same_caster) noexcept
{
    if (same_line(comes, there))
        return same_caster || !comes_back(comes);
    return same_caster && std::ranges::any_of(one_at_a_time, [&](OneAtATime const& these) { return among(comes, these) && among(there, these); });
}

std::array<std::uint32_t, 2> passives_of_form(std::uint8_t form) noexcept
{
    auto const at = std::ranges::find(passives, form, &FormPassives::form);
    return at == passives.end() ? std::array<std::uint32_t, 2>{} : at->spells;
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
