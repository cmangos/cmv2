// SPDX-License-Identifier: MIT
#include "map/world/WeaponBlows.h"

#include "game/client/packets/Combat.h"
#include "game/combat/Damage.h"
#include "game/combat/Magic.h"
#include "game/combat/Rage.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraEffects.h"
#include "map/world/Effects.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Immunities.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/SpellDamage.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"
#include "map/world/Swings.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace cm::map::world
{

namespace attack_of = cm::stats::attack;
namespace rating = gamedata::rating;
namespace flag = client::strike_flag;
using client::Field;
using client::Opcode;
using client::VictimState;
using combat::Outcome;
using link::Expansion;

namespace
{

constexpr std::uint8_t rage = 1; // a power
constexpr std::uint16_t near_ones_hit = 184; // auras: a chance of who strikes this one, near or far, to hit it or to strike it critically
constexpr std::uint16_t far_ones_hit = 185;
constexpr std::uint16_t near_ones_crit = 187;
constexpr std::uint16_t far_ones_crit = 188;
constexpr std::uint32_t never_critical = 0x20000000; // Spell::attributes_ex_b
constexpr std::uint32_t helpless = 0x00040000; // UNIT_FIELD_FLAGS: stunned, or asleep

double chance(MapCopy& m)
{
    return static_cast<double>(roll(m));
}

struct Side // of the two
{
    cm::stats::Stats stats;
    Armed arms;
    std::uint8_t level = 1;
    std::uint8_t class_id = 0;
    gamedata::ClassLevel const* rates = nullptr;

    // What the points of this rating are worth.
    [[nodiscard]] double rated(std::size_t which) const { return rates == nullptr ? 0 : stats.ratings.at(which) * rates->ratings.at(which); }
};

Side side_of(MapCopy const& m, entt::entity who)
{
    Side out;
    out.level = level_of(m, who);
    out.class_id = m.registry().get<Character>(who).identity.class_id;
    out.arms = armed(m, who);
    auto const& shared = m.shared();
    if (auto const* const growth = shared.tables->growth(shared.version))
        out.rates = &growth->rates.at(out.class_id, out.level);
    if (auto const* const stats = stats_of(m, who))
        out.stats = *stats;
    else // nothing is known of it: bare hands, and the skills of its level
    {
        out.stats.defense = 5 * out.level;
        for (auto& one : out.stats.attacks)
            one.skill = 5 * out.level;
        out.stats.attacks[attack_of::main_hand].min = out.stats.attacks[attack_of::main_hand].max = 1;
    }
    return out;
}

bool is_behind(Place const& who, Place const& on)
{
    return std::cos(std::atan2(who.y - on.y, who.x - on.x) - on.orientation) < 0; // more than a quarter of a turn from where it looks
}

bool is_seated(MapCopy const& m, entt::entity who)
{
    auto const state = stand_state(m, who);
    return state >= 1 && state <= 6; // on the ground, on a chair, asleep
}

combat::Striker striker_of(Side const& its, std::size_t hand)
{
    auto const& with = its.stats.attacks.at(hand);
    return {.level = its.level, .skill = with.skill, .hit = with.hit, .critical = with.crit.value, .expertise = with.expertise, .of_a_player = true,
        .two_weapons = its.arms.hands[attack_of::off_hand].held, .spell_caster = its.class_id == 5 || its.class_id == 8 || its.class_id == 9};
}

std::size_t resilience_against(bool far) noexcept
{
    return far ? rating::crit_taken_ranged : rating::crit_taken_melee;
}

float all_of(MapCopy const& m, entt::entity who, std::uint16_t kind)
{
    std::int64_t all = 0;
    each_effect(m, who, kind, [&](std::int64_t amount, auto const&...) { all += amount; });
    return static_cast<float>(all);
}

combat::Target target_of(MapCopy const& m, entt::entity who, entt::entity on, Side const& its, combat::Resilience const& resilience, bool far = false)
{
    auto const& stats = its.stats;
    auto const& hands = its.arms.hands;
    combat::Target out;
    out.level = its.level;
    out.defense = stats.defense;
    out.dodge = stats.dodge.value;
    out.parry = hands[attack_of::main_hand].held || hands[attack_of::off_hand].held ? stats.parry.value : 0;
    out.block = its.arms.shield ? stats.block.value : 0;
    out.missed = -all_of(m, on, far ? far_ones_hit : near_ones_hit);
    out.critical_taken = all_of(m, on, far ? far_ones_crit : near_ones_crit) - static_cast<float>(resilience.critical_chance);
    out.of_a_player = true;
    out.player = true;
    out.behind = is_behind(m.place(who), m.place(on));
    out.helpless = is_casting(m, on) || (m.get(on, Field::UNIT_FIELD_FLAGS) & helpless) != 0;
    out.seated = is_seated(m, on);
    if (m.shared().version >= Expansion::wotlk && its.rates != nullptr)
    {
        out.rated_defense = static_cast<std::int32_t>(its.rated(rating::defense));
        auto const avoidance = gamedata::avoidance_of(m.shared().tables_of_rules().avoidance, its.class_id);
        out.missed_most = static_cast<float>(avoidance.missed_most);
        out.diminishing = static_cast<float>(avoidance.slope);
    }
    return out;
}

// What its armour leaves of the target's.
double armor_of(Side const& target, Side const& striker)
{
    auto const ignored = -std::min(striker.stats.target_resistances[0], 0);
    return combat::armor_left(target.stats.resistances[0], ignored, static_cast<double>(striker.stats.armor_penetration), target.level);
}

std::uint8_t bit(std::uint8_t school) noexcept
{
    return static_cast<std::uint8_t>(1U << std::min<std::uint8_t>(school, 6));
}

std::vector<combat::Part> parts_of(MapCopy& m, Side const& striker, Side const& target, std::size_t hand)
{
    auto const& with = striker.stats.attacks.at(hand);
    auto const& weapon = striker.arms.hands.at(hand);
    auto const between = [&](float min, float max) { return static_cast<double>(min) + (chance(m) * static_cast<double>(std::max(max - min, 0.0F))); };
    std::vector<combat::Part> out{{.schools = bit(weapon.school), .damage = between(with.min, with.max), .resisted = 0}};
    if (weapon.more.max > 0)
        out.push_back({.schools = bit(weapon.more.school), .damage = between(weapon.more.min, weapon.more.max), .resisted = 0});
    for (auto& part : out)
        if (part.schools != combat::physical)
        {
            combat::MagicTarget resists;
            resists.level = target.level;
            resists.of_a_player = true;
            combat::to_schools(resists, part.schools, target.stats.resistances);
            part.resisted = combat::resisted_share(m.shared().version, combat::average_resisted(m.shared().version, striker.level, striker.stats.spell_penetration, resists), chance(m));
        }
    return out;
}

VictimState state_of(Outcome outcome)
{
    switch (outcome)
    {
    case Outcome::missed: return VictimState::untouched;
    case Outcome::dodged: return VictimState::dodged;
    case Outcome::parried: return VictimState::parried;
    default: return VictimState::struck; // a blocked one too
    }
}

std::uint32_t flags_of(Outcome outcome, combat::Table const& table, Hit const& hit)
{
    bool const nothing_left = hit.absorbed != 0 && hit.damage == 0;
    std::uint32_t out = flag::both_players;
    if (outcome == Outcome::missed)
        out |= flag::miss;
    else if (!nothing_left)
        out |= flag::reaches; // a dodged one too
    if (hit.hand == Hit::Hand::off)
        out |= flag::off_hand;
    if (hit.absorbed != 0)
        out |= nothing_left ? flag::all_absorbed : flag::partly_absorbed;
    if (hit.resisted > 0)
        out |= hit.damage == 0 && hit.absorbed == 0 ? flag::all_resisted : flag::partly_resisted;
    if (outcome == Outcome::critical)
        out |= flag::critical;
    if (outcome == Outcome::glancing)
        out |= flag::glancing;
    if (outcome == Outcome::crushing)
        out |= flag::crushing;
    auto const looked_at = table.looked_at(outcome);
    out |= (looked_at & 1U) != 0 ? flag::table_dodge : 0U;
    out |= (looked_at & 2U) != 0 ? flag::table_parry : 0U;
    out |= (looked_at & 4U) != 0 ? flag::table_block : 0U;
    return out;
}

std::optional<client::Miss> miss_of(Outcome outcome)
{
    switch (outcome)
    {
    case Outcome::missed: return client::Miss::missed;
    case Outcome::dodged: return client::Miss::dodged;
    case Outcome::parried: return client::Miss::parried;
    default: return std::nullopt;
    }
}

// Both its weapon and what else it does are of schools that do nothing to this one.
bool is_immune(MapCopy const& m, entt::entity on, Armed::Hand const& weapon)
{
    return immune_to_damage(m, on, bit(weapon.school)) && (weapon.more.max <= 0 || immune_to_damage(m, on, bit(weapon.more.school)));
}
Taken tell_it_is_immune(MapCopy& m, entt::entity who, entt::entity on, Hit::Hand hand, std::uint8_t school)
{
    Hit const hit{.kind = Hit::Kind::weapon, .hand = hand, .spell = 0, .schools = school, .missed = client::Miss::immune};
    client::Strike const told{.units = {.attacker = m.ref(who).guid, .victim = m.ref(on).guid}, .flags = flag::both_players | (hand == Hit::Hand::off ? flag::off_hand : 0U),
        .state = VictimState::immune, .lines = {{.schools = school}}};
    return strike(m, {.by = who, .on = on, .hit = hit}, [&](MapCopy& map, Taken const&) {
        if (auto const body = client::write_strike(told))
            map.send(watchers(map, on, true), Opcode::SMSG_ATTACKERSTATEUPDATE, *body);
    });
}

std::size_t attack_with(gamedata::Spell const& spell) noexcept
{
    switch (hand_of(spell))
    {
    case Hit::Hand::off: return attack_of::off_hand;
    case Hit::Hand::ranged: return attack_of::ranged;
    default: return attack_of::main_hand;
    }
}

struct Two // who strikes with a spell, and on whom
{
    combat::Striker striker;
    combat::Target target;
};
Two two_of(MapCopy const& m, entt::entity by, entt::entity on, gamedata::Spell const& spell, spells::Modifiers const* modifiers)
{
    bool const far = hand_of(spell) == Hit::Hand::ranged;
    auto const mine = side_of(m, by);
    auto const its = side_of(m, on);
    auto const resilience = combat::resilience(m.shared().version, static_cast<float>(its.rated(resilience_against(far))));
    Two out{.striker = striker_of(mine, attack_with(spell)), .target = target_of(m, by, on, its, resilience, far)};
    if (far && (spell.attributes & spells::attribute::ranged_slot) == 0) // a hammer of light: of no weapon
        out.striker.skill = 5 * mine.level;
    if (far)
        out.target.seated = false; // that is for who stands near
    if (modifiers != nullptr)
    {
        out.striker.hit = static_cast<float>(modifiers->apply(spell, spells::Op::resisted, static_cast<double>(out.striker.hit)));
        out.striker.critical = static_cast<float>(modifiers->apply(spell, spells::Op::critical_chance, static_cast<double>(out.striker.critical)));
    }
    return out;
}

} // namespace

Taken strike_with_weapon(MapCopy& m, entt::entity who, entt::entity on, Hit::Hand hand)
{
    if (!may_strike(m, who, on)) // asked before its shields lose anything
        return {};
    auto const version = m.shared().version;
    auto const with = hand == Hit::Hand::off ? attack_of::off_hand : attack_of::main_hand;
    auto const mine = side_of(m, who);
    auto const its = side_of(m, on);
    if (auto const& weapon = mine.arms.hands.at(with); is_immune(m, on, weapon))
        return tell_it_is_immune(m, who, on, hand, bit(weapon.school));
    auto const resilience = combat::resilience(version, static_cast<float>(its.rated(resilience_against(false))));
    auto const striker = striker_of(mine, with);
    auto const target = target_of(m, who, on, its, resilience);

    auto const table = combat::table(version, combat::Blow::weapon, striker, target);
    auto const outcome = table.at(chance(m));
    auto parts = parts_of(m, mine, its, with);
    for (auto& part : parts) // each of its own school
        part.damage *= immune_to_damage(m, on, part.schools) ? 0 : damage_taken(m, on, part.schools);
    auto shields = shields_of(m, on);
    combat::Defenses const defenses{.armor = armor_of(its, mine), .block_value = its.stats.block_value, .taken = 1, .resilience = resilience, .shields = shields.all,
        .mana = shields.mana, .health = m.get(on, Field::UNIT_FIELD_HEALTH)};
    auto const damage = combat::strike_damage(version, outcome, parts, striker, target, defenses, combat::critical_factor(false, 0, 0), {}); // no player glances

    Hit hit{.kind = Hit::Kind::weapon, .hand = hand, .spell = 0, .schools = 0, .missed = miss_of(outcome), .critical = outcome == Outcome::critical, .damage = damage.total,
        .blocked = damage.blocked};
    client::Strike told{.units = {.attacker = m.ref(who).guid, .victim = m.ref(on).guid}, .state = state_of(outcome), .total = damage.total, .lines = {}, .blocked = damage.blocked};
    for (auto const& part : damage.parts)
    {
        hit.schools |= part.schools;
        hit.absorbed += part.absorbed;
        hit.resisted += part.resisted;
        told.lines.push_back({.schools = part.schools, .damage = part.damage, .absorbed = part.absorbed, .resisted = part.resisted});
    }
    told.flags = flags_of(outcome, table, hit);
    if (hit.absorbed != 0)
        keep(m, on, shields, damage.mana);
    auto const won = power_kind(m, who) == rage
                         ? combat::rage_of_striking(version, mine.level, {.damage = damage.for_rage, .weapon_ms = mine.arms.hands.at(with).written_ms,
                                                                             .off_hand = hand == Hit::Hand::off, .critical = hit.critical})
                         : 0U;
    if (won != 0)
        told.rage = won;

    bool done = false; // missed or not
    auto const taken = strike(m, {.by = who, .on = on, .hit = hit}, [&](MapCopy& map, Taken const& took) {
        done = true;
        told.overkill = took.too_much;
        if (auto const body = client::write_strike(told))
            map.send(watchers(map, on, true), Opcode::SMSG_ATTACKERSTATEUPDATE, *body);
    });
    if (!done)
        return taken;
    if (won != 0)
        change_power(m, who, rage, won);
    if (outcome == Outcome::parried)
        strike_sooner(m, on);
    if (taken.landed && !taken.died)
        angers(m, who, on, damage.raw, damage.for_rage);
    return taken;
}

// --- For a spell ---

bool strikes_with_a_weapon(gamedata::Spell const& spell) noexcept
{
    return spell.defense_type == 2 || spell.defense_type == 3;
}

Hit::Hand hand_of(gamedata::Spell const& spell) noexcept
{
    using namespace spells::attribute_ex_c;
    if (spell.defense_type == 3 || (spell.attributes & spells::attribute::ranged_slot) != 0) // a wand's is of magic
        return Hit::Hand::ranged;
    return (spell.attributes_ex_c & (main_hand_weapon | off_hand_weapon)) == off_hand_weapon ? Hit::Hand::off : Hit::Hand::main; // one of both strikes with the first
}

bool is_weapon_damage(std::uint8_t effect) noexcept
{
    return effect == spell_effect::weapon_damage || effect == spell_effect::weapon_damage_too || effect == spell_effect::weapon_part ||
           effect == spell_effect::normal_weapon_damage;
}

combat::Table chances_of(MapCopy const& m, Ability const& it)
{
    auto const two = two_of(m, it.by, it.on, it.spell, it.how.modifiers);
    auto const kind = hand_of(it.spell) == Hit::Hand::ranged ? combat::Blow::ranged : combat::Blow::ability;
    auto out = combat::table(m.shared().version, kind, two.striker, two.target);
    auto const set = [&out](Outcome outcome, double chance) { out.chances.at(static_cast<std::size_t>(outcome)) = chance; };
    if ((it.spell.attributes & spells::attribute::no_active_defense) != 0)
    {
        set(Outcome::dodged, 0);
        set(Outcome::parried, 0);
    }
    else if ((it.spell.attributes_ex_c & spells::attribute_ex_c::blocked_whole) != 0)
        set(Outcome::blocked, combat::block_chance(two.striker, two.target));
    return out;
}

double critical_chance_of(MapCopy const& m, Ability const& it)
{
    if ((it.spell.attributes_ex_b & never_critical) != 0)
        return 0;
    auto const two = two_of(m, it.by, it.on, it.spell, it.how.modifiers);
    return combat::critical_chance(two.striker, two.target);
}

double weapon_damage(MapCopy& m, entt::entity who, gamedata::Spell const& spell, std::uint8_t effects, spells::Caster const& how)
{
    auto const mine = side_of(m, who);
    auto const hand = attack_with(spell);
    auto const& attack = mine.stats.attacks.at(hand);
    double added = 0;
    double part = 1;
    bool normal = false;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        auto const effect = spell.effect.at(i);
        if ((effects >> i & 1U) == 0 || !is_weapon_damage(effect))
            continue;
        auto const amount = static_cast<double>(spells::amount(spell, i, how).at(roll(m)));
        if (effect == spell_effect::weapon_part)
        {
            part *= amount / 100;
            added *= amount / 100;
            continue;
        }
        added += amount + added_by_power(m, who, spell, i, how, PowerOf::damage);
        normal = normal || effect == spell_effect::normal_weapon_damage;
    }
    auto const& weapon = mine.arms.hands.at(hand);
    auto strike = static_cast<double>(attack.min) + (chance(m) * static_cast<double>(std::max(attack.max - attack.min, 0.0F)));
    if (normal)
        strike += static_cast<double>(attack.a_second) * (combat::normal_seconds(weapon.kind) - (weapon.written_ms / 1000.0));
    return std::max(0.0, (strike * part) + (added * static_cast<double>(attack.factor)));
}

bool is_blocked(MapCopy& m, entt::entity by, entt::entity on, gamedata::Spell const& spell)
{
    if (!strikes_with_a_weapon(spell) || (spell.attributes & spells::attribute::no_active_defense) != 0 ||
        (spell.attributes_ex_c & spells::attribute_ex_c::blocked_whole) != 0)
        return false;
    auto const two = two_of(m, by, on, spell, nullptr);
    auto const chances = combat::block_chance(two.striker, two.target);
    return chances > 0 && chance(m) * 100 < chances;
}

double armor_against(MapCopy const& m, entt::entity by, entt::entity on)
{
    return armor_of(side_of(m, on), side_of(m, by));
}

void angers(MapCopy& m, entt::entity by, entt::entity on, double raw, double damage)
{
    if (power_kind(m, on) != rage)
        return;
    auto const version = m.shared().version;
    change_power(m, on, rage, combat::rage_of_being_struck(version, level_of(m, on), level_of(m, by), version >= Expansion::wotlk ? raw : damage));
}

} // namespace cm::map::world
