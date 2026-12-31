// SPDX-License-Identifier: MIT
#include "map/world/WeaponBlows.h"

#include "game/client/packets/Combat.h"
#include "game/combat/Damage.h"
#include "game/combat/Magic.h"
#include "game/combat/Rage.h"
#include "map/world/Effects.h"
#include "map/world/Emotes.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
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

combat::Target target_of(MapCopy const& m, entt::entity who, entt::entity on, Side const& its, combat::Resilience const& resilience)
{
    auto const& stats = its.stats;
    auto const& hands = its.arms.hands;
    combat::Target out;
    out.level = its.level;
    out.defense = stats.defense;
    out.dodge = stats.dodge.value;
    out.parry = hands[attack_of::main_hand].held || hands[attack_of::off_hand].held ? stats.parry.value : 0;
    out.block = its.arms.shield ? stats.block.value : 0;
    out.critical_taken = -static_cast<float>(resilience.critical_chance);
    out.of_a_player = true;
    out.player = true;
    out.behind = is_behind(m.place(who), m.place(on));
    out.helpless = is_casting(m, on) || (m.get(on, Field::UNIT_FIELD_FLAGS) & helpless) != 0;
    out.seated = is_seated(m, on);
    if (m.shared().version >= Expansion::wotlk && its.rates != nullptr)
    {
        out.rated_defense = static_cast<std::int32_t>(its.rated(rating::defense));
        out.missed_most = its.class_id == 1 || its.class_id == 2 || its.class_id == 6 ? 16.0F : 0.0F;
        out.diminishing = static_cast<float>(its.rates->avoidance_slope);
    }
    return out;
}

// What its armour leaves of the target's.
double armor_of(Side const& target, Side const& striker)
{
    auto const ignored = -std::min(striker.stats.target_resistances[0], 0);
    return combat::armor_left(target.stats.resistances[0], ignored, static_cast<double>(striker.stats.armor_penetration), target.level);
}

std::vector<combat::Part> parts_of(MapCopy& m, Side const& striker, Side const& target, std::size_t hand)
{
    auto const& with = striker.stats.attacks.at(hand);
    auto const& weapon = striker.arms.hands.at(hand);
    auto const between = [&](float min, float max) { return static_cast<double>(min) + (chance(m) * static_cast<double>(std::max(max - min, 0.0F))); };
    auto const bit = [](std::uint8_t school) { return static_cast<std::uint8_t>(1U << std::min<std::uint8_t>(school, 6)); };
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

} // namespace

Taken strike_with_weapon(MapCopy& m, entt::entity who, entt::entity on, Hit::Hand hand)
{
    auto const version = m.shared().version;
    auto const with = hand == Hit::Hand::off ? attack_of::off_hand : attack_of::main_hand;
    auto const mine = side_of(m, who);
    auto const its = side_of(m, on);
    auto const resilience = combat::resilience(version, static_cast<float>(its.rated(rating::crit_taken_melee)));
    auto const striker = striker_of(mine, with);
    auto const target = target_of(m, who, on, its, resilience);

    auto const table = combat::table(version, combat::Blow::weapon, striker, target);
    auto const outcome = table.at(chance(m));
    auto const parts = parts_of(m, mine, its, with);
    combat::Defenses const defenses{.armor = armor_of(its, mine), .block_value = its.stats.block_value, .taken = 1, .resilience = resilience, .shields = {},
        .mana = 0, .health = m.get(on, Field::UNIT_FIELD_HEALTH)};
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
    if (taken.landed && !taken.died && power_kind(m, on) == rage)
        change_power(m, on, rage, combat::rage_of_being_struck(version, its.level, mine.level, version >= Expansion::wotlk ? damage.raw : damage.for_rage));
    return taken;
}

} // namespace cm::map::world
