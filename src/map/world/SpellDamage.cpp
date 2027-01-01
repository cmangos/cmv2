// SPDX-License-Identifier: MIT
#include "map/world/SpellDamage.h"

#include "game/combat/Damage.h"
#include "game/combat/Magic.h"
#include "game/combat/PowerShares.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraEffects.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/ComboPoints.h"
#include "map/world/Effects.h"
#include "map/world/Fighting.h"
#include "map/world/Resisting.h"
#include "map/world/Shared.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"
#include "map/world/WeaponBlows.h"
#include "rules/Game.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

using spells::Op;

namespace
{

constexpr std::uint32_t never_critical = 0x20000000;         // Spell::attributes_ex_b
constexpr std::uint32_t whatever_its_target_has = 0x00000100; // attributes_ex_d: nothing its target has changes it
constexpr std::uint32_t without_percents = 0x20000000;       // attributes_ex_f: those of its caster
constexpr std::uint8_t mana = 0;

template <class T>
T best_of(std::array<T, 7> const& by_school, std::uint8_t schools)
{
    std::optional<T> best;
    for (std::size_t school = 0; school < by_school.size(); ++school)
        if ((schools >> school & 1U) != 0 && (!best || by_school.at(school) > *best))
            best = by_school.at(school);
    return best.value_or(T{});
}

double modified(gamedata::Spell const& spell, spells::Caster const& how, Op op, double value)
{
    return how.modifiers == nullptr ? value : how.modifiers->apply(spell, op, value);
}

double percent(double value) // 10: 1.1
{
    return std::max(0.0, 1 + (value / 100));
}

// Against this spell.
combat::Resilience resilience_of(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    auto const& shared = m.shared();
    auto const* const growth = shared.tables->growth(shared.version);
    auto const* const its = stats_of(m, who);
    if (growth == nullptr || its == nullptr)
        return {};
    auto const& rates = growth->rates.at(m.registry().get<Character>(who).identity.class_id, std::min(level_of(m, who), growth->rates.max_level()));
    auto const by_a_weapon = hand_of(spell) == Hit::Hand::ranged ? gamedata::rating::crit_taken_ranged : gamedata::rating::crit_taken_melee;
    auto const rating = strikes_with_a_weapon(spell) ? by_a_weapon : gamedata::rating::crit_taken_spell;
    return combat::resilience(shared.version, static_cast<float>(its->ratings.at(rating) * rates.ratings.at(rating)));
}

} // namespace

double damage_taken(MapCopy const& m, entt::entity who, std::uint8_t schools)
{
    double all = 1;
    each_effect(m, who, aura_kind::damage_taken, [&](std::int64_t amount, std::uint32_t of, auto const&...) {
        if ((of & schools) != 0)
            all *= percent(static_cast<double>(amount));
    });
    return all;
}

double damage_taken_from(MapCopy const& m, entt::entity by, entt::entity on, gamedata::Spell const& spell)
{
    if (by == entt::null)
        return 1;
    double all = 1;
    auto const guid = m.ref(by).guid;
    each_effect(m, on, aura_kind::damage_taken_from_it, [&](std::int64_t amount, std::uint32_t, gamedata::Spell const& its, Aura const& aura, std::size_t i) {
        if (aura.caster == guid && magic(m)->masks.aims_at(its, i, spell))
            all *= percent(static_cast<double>(amount));
    });
    return all;
}

Shields shields_of(MapCopy const& m, entt::entity who)
{
    Shields out;
    out.mana = power_now(m, who, mana);
    for (auto const kind : {aura_kind::absorbs, aura_kind::absorbs_for_mana})
        each_effect(m, who, kind, [&](std::int64_t amount, std::uint32_t of, gamedata::Spell const& spell, Aura const& aura, std::size_t i) {
            if (aura.origin != Aura::Origin::cast)
                return; // one that never ends is a talent's, with a rule of its own
            double cost = 0;
            if (kind == aura_kind::absorbs_for_mana)
            {
                cost = static_cast<double>(spell.effect_amplitude.at(i));
                if (auto const* const modifiers = modifiers_of(m, who))
                    cost = modifiers->apply(spell, Op::value_factor, cost);
            }
            out.all.push_back({.schools = static_cast<std::uint8_t>(of & 0x7FU), .left = static_cast<std::int32_t>(std::clamp<std::int64_t>(amount, 0, INT32_MAX)),
                .mana = static_cast<float>(cost)});
            out.from.emplace_back(aura.id, i);
        });
    return out;
}

void keep(MapCopy& m, entt::entity who, Shields const& shields, std::uint32_t cost)
{
    if (cost != 0)
        change_power(m, who, mana, -std::int64_t{cost});
    std::vector<std::uint32_t> empty;
    for (std::size_t i = 0; i < shields.all.size(); ++i)
    {
        auto const [id, effect] = shields.from.at(i);
        auto& auras = m.registry().get<Auras>(who).all;
        auto const at = std::ranges::find(auras, id, &Aura::id);
        if (at == auras.end())
            continue;
        at->amounts.at(effect) = shields.all.at(i).left / std::max<std::int32_t>(at->stacks, 1);
        if (shields.all.at(i).left <= 0)
            empty.push_back(id);
    }
    for (auto const id : empty)
        remove_aura(m, who, id, Ending::broken);
    if (!empty.empty())
        settle(m, who);
}

double added_by_power(MapCopy const& m, entt::entity caster, gamedata::Spell const& spell, std::size_t effect, spells::Caster const& how, PowerOf of, double dice)
{
    auto const* const stats = stats_of(m, caster);
    if (stats == nullptr || (spell.attributes_ex_c & spells::attribute_ex_c::no_modifiers) != 0)
        return 0;
    auto const& shared = m.shared();
    auto const& shares = shared.own ? shared.own->powers : rules::original_game(shared.version).powers;
    auto const share = combat::power_share(shared.version, shares, spell, effect, how.combo_points).value_or(combat::PowerShare{});
    double added = 0;
    if (share.spell != 0)
    {
        auto const schools = spells::schools_of(spell);
        double const power = of == PowerOf::healing ? stats->healing : best_of(stats->spell_damage_up, schools) + best_of(stats->spell_damage_down, schools);
        added = power * spells::power_part(spell, how, share.spell) * combat::low_rank_kept(shared.version, spell, level_of(m, caster), true);
    }
    if (share.attack != 0)
        added += (share.attack + ((share.attack_most - share.attack) * dice)) * (combat::of_ranged_power(spell) ? stats->ranged_attack_power : stats->attack_power).total;
    return added;
}

double damage_of(MapCopy const& m, entt::entity caster, gamedata::Spell const& spell, std::size_t effect, spells::Caster const& how, double amount, bool tick, double dice)
{
    amount += added_by_power(m, caster, spell, effect, how, PowerOf::damage, dice);
    if (auto const* const stats = stats_of(m, caster);
        stats != nullptr && (spell.attributes_ex_c & spells::attribute_ex_c::no_modifiers) == 0 && (spell.attributes_ex_f & without_percents) == 0)
        amount *= static_cast<double>(best_of(stats->spell_damage_factor, spells::schools_of(spell)));
    return std::max(0.0, modified(spell, how, tick ? Op::periodic_damage : Op::damage, amount));
}

bool is_critical(MapCopy& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how)
{
    if (on != entt::null && strikes_with_a_weapon(spell))
        return static_cast<double>(roll(m)) * 100 < critical_chance_of(m, {.spell = spell, .by = caster, .on = on, .how = how});
    auto const* const stats = stats_of(m, caster);
    if (stats == nullptr || (spell.attributes_ex_b & never_critical) != 0 || (on != entt::null && spell.defense_type != of_magic))
        return false;
    std::array<float, 7> chances{};
    for (std::size_t school = 0; school < chances.size(); ++school)
        chances.at(school) = stats->spell_crit.at(school).value;
    auto const own = modified(spell, how, Op::critical_chance, static_cast<double>(best_of(chances, spells::schools_of(spell))));
    auto const less = on == entt::null ? 0 : resilience_of(m, on, spell).critical_chance;
    return static_cast<double>(roll(m)) * 100 < combat::magic_critical_chance(true, static_cast<float>(own), static_cast<float>(-less));
}

bool is_critical_tick(MapCopy& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell)
{
    if (caster == entt::null || m.shared().version < link::Expansion::wotlk)
        return false;
    constexpr std::uint8_t rogue = 8;
    constexpr std::uint32_t rupture = 0x00100000;
    bool may_be = spell.spell_class_set == rogue && (spell.spell_class_mask[0] & rupture) != 0; // whatever its talents (measured)
    each_effect(m, caster, aura_kind::critical_ticks, [&](std::int64_t, std::uint32_t, gamedata::Spell const& its, Aura const&, std::size_t i) {
        may_be = may_be || magic(m)->masks.aims_at(its, i, spell);
    });
    return may_be && is_critical(m, caster, on, spell, caster_of(m, caster, spell));
}

Taken harm(MapCopy& m, Harm const& harm, TellHarm const& tell)
{
    auto const& spell = harm.spell;
    // Asked before its shields lose anything.
    if (harm.by != entt::null && harm.by != harm.on && !may_strike(m, harm.by, harm.on))
        return {};
    auto const version = m.shared().version;
    auto const schools = spells::schools_of(spell);
    combat::SpellBlow blow{.schools = schools, .amount = harm.amount, .resisted = share_resisted(m, harm.by, harm.level, harm.on, spell), .tick = harm.tick,
        .by_a_player = harm.by != harm.on, .caster_level = harm.level};
    bool const ability = !harm.tick && harm.by != entt::null && harm.by != harm.on && strikes_with_a_weapon(spell);
    if (harm.critical)
    {
        auto const* const modifiers = harm.by == entt::null ? nullptr : modifiers_of(m, harm.by);
        auto const talents = modifiers == nullptr ? 0 : modifiers->sum(spell, Op::critical_damage).percent - 100;
        blow.critical = combat::critical_factor(!strikes_with_a_weapon(spell), 0, static_cast<float>(talents));
    }
    auto shields = shields_of(m, harm.on);
    combat::Defenses defenses{.shields = shields.all, .mana = shields.mana};
    auto const* const its = stats_of(m, harm.on);
    if (its != nullptr && (schools & combat::physical) != 0)
        defenses.armor = harm.by == entt::null || harm.by == harm.on ? its->resistances.at(0) : armor_against(m, harm.by, harm.on);
    if (ability && is_blocked(m, harm.by, harm.on, spell))
    {
        blow.blocked = true;
        defenses.block_value = its == nullptr ? 0 : its->block_value;
    }
    if ((spell.attributes_ex_d & whatever_its_target_has) == 0)
        defenses.taken = damage_taken(m, harm.on, schools) * damage_taken_from(m, harm.by, harm.on, spell);
    if (harm.by != harm.on)
        defenses.resilience = resilience_of(m, harm.on, spell);
    auto const damage = combat::spell_damage(version, blow, defenses);
    auto const& told = damage.parts.front();
    if (told.absorbed != 0)
        keep(m, harm.on, shields, damage.mana);

    auto const kind = ability ? Hit::Kind::ability : Hit::Kind::magic;
    Hit const hit{.kind = harm.tick ? Hit::Kind::tick : kind, .hand = ability ? hand_of(spell) : Hit::Hand::main, .spell = spell.id, .schools = schools,
        .critical = harm.critical, .by_a_proc = harm.by_a_proc, .damage = damage.total, .absorbed = told.absorbed, .resisted = told.resisted, .blocked = damage.blocked, .from = harm.from};
    Journal const journal = tell ? Journal{[&](MapCopy& on, Taken const& taken) { tell(on, hit, taken); }} : Journal{};
    auto const taken = strike(m, {.by = harm.by, .on = harm.on, .hit = hit}, journal);
    if (ability && taken.landed && !taken.died && (schools & combat::physical) != 0)
        angers(m, harm.by, harm.on, damage.raw * defenses.taken * blow.critical, damage.for_rage);
    return taken;
}

double healing_taken(MapCopy const& m, entt::entity on, double amount)
{
    std::int64_t least = 0;
    std::int64_t most = 0;
    each_effect(m, on, aura_kind::healing_taken, [&](std::int64_t its, auto const&...) {
        least = std::min(least, its);
        most = std::max(most, its);
    });
    return amount * percent(static_cast<double>(least)) * percent(static_cast<double>(most));
}

bool does_nothing(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    constexpr std::uint8_t dummy = 3;
    constexpr std::uint8_t warlock = 5;
    if (spell.effect.at(effect) == dummy && is_finishing(spell))
        return true; // Eviscerate, Slice and Dice
    if (spell.spell_class_set != warlock || !spells::has_aura(spell, aura_kind::harms))
        return false;
    return (spell.effect.at(effect) == dummy && (spell.spell_class_mask[0] & 0x02U) != 0) ||              // Corruption, of some ranks
           (spell.effect.at(effect) == spell_effect::script && (spell.spell_class_mask[0] & 0x04U) != 0); // Immolate
}

std::string_view left_to_a_script(gamedata::Spell const& spell, link::Expansion version) noexcept
{
    constexpr std::uint32_t wyvern_sting = 1721; // Spell::spell_icon
    if (spell.spell_icon == wyvern_sting && spells::has_aura(spell, aura_kind::stuns))
        return "its poison comes when its sleep ends";
    struct Line // spells of a family, by their bits
    {
        std::uint8_t family = 0;
        std::array<std::uint32_t, 3> mask{};
        std::string_view why;
    };
    constexpr std::uint8_t mage = 3;
    constexpr std::uint8_t warrior = 4;
    constexpr std::uint8_t warlock = 5;
    constexpr std::uint8_t priest = 6;
    constexpr std::uint8_t druid = 7;
    constexpr std::uint8_t rogue = 8;
    constexpr std::uint8_t hunter = 9;
    constexpr std::uint8_t paladin = 10;
    constexpr std::uint8_t shaman = 11;
    constexpr std::uint8_t death_knight = 15;
    constexpr std::array lines{
        Line{mage, {0x00020000, 0, 0}, "it does more to who is frozen"},                   // Ice Lance
        Line{warlock, {0x00000200, 0x00800000, 0}, "it takes another spell away"},         // Conflagrate
        Line{warlock, {0, 0x00000040, 0}, "it does more to who burns"},                    // Incinerate
        Line{warlock, {0x00000400, 0, 0}, "it harms more and more"},                       // Curse of Agony
        Line{warlock, {0, 0x00000002, 0}, "it may not be for a player, and calls a demon"}, // Curse of Doom
        Line{warlock, {0, 0x00000100, 0}, "it strikes who takes it away"},                 // Unstable Affliction
        Line{priest, {0, 0x00000002, 0}, "it strikes back who casts it"},                  // Shadow Word: Death
        Line{paladin, {0, 0x00000008, 0}, "it counts the stacks of another spell"},        // Judgement of Vengeance
        Line{shaman, {0, 0x00001000, 0}, "it is critical on who burns"},                   // Lava Burst
        Line{warrior, {0, 0x00000400, 0}, "its amount is a part of the attack power"},                    // Bloodthirst
        Line{warrior, {0, 0x00000100, 0}, "its amount is a part of the attack power"},                    // Victory Rush
        Line{warrior, {0, 0x00000200, 0}, "the value of the shield is added to it"},                      // Shield Slam
        Line{warrior, {0x20000000, 0, 0}, "it takes the rage that is left"},                                // Execute
        Line{warrior, {0x00004000, 0x00000040, 0}, "it counts the stacks of another spell"},              // Devastate
        Line{rogue, {0, 0x00000008, 0}, "it takes doses of a poison away"},                               // Envenom
        Line{rogue, {0, 0x00000006, 0}, "it does more to who is poisoned"},                               // Mutilate, of each hand
        Line{rogue, {0, 0x00040000, 0}, "it throws the two weapons, and does more with daggers"},         // Fan of Knives
        Line{hunter, {0, 0x00000001, 0}, "it does more to who is dazed"},                                 // Steady Shot
        Line{paladin, {0, 0x00008000, 0}, "it begins the judgements again"},                              // Crusader Strike
        Line{paladin, {0, 0x00140000, 0}, "it counts the weapon or the shield its own way"},              // Hammer, Shield of (the) Righteous(ness)
        Line{paladin, {0, 0x00000400, 0}, "it strikes back who casts it"},                                // Seal of Blood
        Line{death_knight, {0x00040000, 0, 0}, "it does more to who has a disease"},                       // Blood Boil
        Line{death_knight, {0x01400010, 0x08020000, 0}, "it counts the diseases of its target"},          // Blood, Heart, Death and Scourge Strike, Obliterate
    };
    constexpr Line at_first{warrior, {0x02000000, 0, 0}, "its amount is a part of the attack power, or of the value of the shield"}; // Bloodthirst, Shield Slam in 1.12.1
    constexpr Line with_the_rest{druid, {0x00800000, 0, 0}, "it takes the energy that is left"}; // Ferocious Bite
    constexpr Line with_the_weapon{warrior, {0x00000020, 0, 0}, "a part of the weapon is added to each tick"}; // Rend, since 2.4.3
    constexpr Line with_a_dagger{rogue, {0x44000000, 0, 0}, "it does more with a dagger"};                    // Ghostly Strike, in 3.3.5a
    // The bits alone are not enough: the same are on what goes with these spells.
    if (!std::ranges::any_of(spell.effect, [](std::uint8_t effect) { return effect == spell_effect::damage || is_weapon_damage(effect); }) &&
        !spells::has_aura(spell, aura_kind::absorbs) && !spells::has_aura(spell, aura_kind::harms))
        return {};
    auto const is_it = [&](Line const& line) {
        return line.family == spell.spell_class_set &&
               ((line.mask[0] & spell.spell_class_mask[0]) | (line.mask[1] & spell.spell_class_mask[1]) | (line.mask[2] & spell.spell_class_mask[2])) != 0;
    };
    if (spells::has_effect(spell, spell_effect::damage)) // a Mortal Strike and a Rip have the same bits
    {
        if (version == link::Expansion::classic && is_it(at_first))
            return at_first.why;
        if (is_it(with_the_rest))
            return with_the_rest.why;
    }
    if (version >= link::Expansion::tbc && is_it(with_the_weapon))
        return with_the_weapon.why;
    if (version >= link::Expansion::wotlk && is_it(with_a_dagger))
        return with_a_dagger.why;
    auto const at = std::ranges::find_if(lines, is_it);
    return at == lines.end() ? std::string_view{} : at->why;
}

} // namespace cm::map::world
