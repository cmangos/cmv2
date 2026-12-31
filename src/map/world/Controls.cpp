// SPDX-License-Identifier: MIT
#include "map/world/Controls.h"

#include "game/spells/Attributes.h"
#include "game/spells/Formulas.h"
#include "game/spells/ProcTable.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Effects.h"
#include "map/world/Flights.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace cm::map::world
{

using client::Field;

namespace
{

namespace flag // UNIT_FIELD_FLAGS
{
constexpr std::uint32_t silenced = 0x00002000;
constexpr std::uint32_t pacified = 0x00020000;
constexpr std::uint32_t stunned = 0x00040000;
constexpr std::uint32_t disarmed = 0x00200000;
constexpr std::uint32_t confused = 0x00400000;
constexpr std::uint32_t fleeing = 0x00800000;
constexpr std::uint32_t of_auras = silenced | pacified | disarmed | confused | fleeing; // and of nothing else
} // namespace flag
namespace flag_2 // UNIT_FIELD_FLAGS_2, in 3.3.5a
{
constexpr std::uint32_t other_hand_disarmed = 0x00000080;
constexpr std::uint32_t ranged_disarmed = 0x00000400;
} // namespace flag_2
constexpr std::uint32_t frozen = 0x00000008; // UNIT_FIELD_AURASTATE
constexpr std::uint32_t not_shielded = 0x00020000; // likewise, by a priest: 2.4.3 alone. 1.12.1 has an immunity for it, 3.3.5a looks for the aura

constexpr std::uint8_t bit(Hold why) noexcept
{
    return static_cast<std::uint8_t>(why);
}
constexpr std::uint8_t cannot_act = bit(Hold::death) | bit(Hold::logout) | bit(Hold::stun);

struct Holds // on this map
{
    std::uint8_t by = 0; // Hold
};

void set_bits(MapCopy& m, entt::entity who, Field field, std::uint32_t bits, std::uint32_t those)
{
    m.set(who, field, (m.get(who, field) & ~those) | bits, m.by(who));
}

void change(MapCopy& m, entt::entity who, std::uint8_t to, bool told)
{
    auto& its = m.registry().get<Holds>(who);
    auto const before = std::exchange(its.by, to);
    if (told && (before != 0) != (to != 0))
    {
        if (to != 0)
        {
            stop_on_its_way(m, who);
            break_off_flight(m, who);
        }
        order_root(m, who, to != 0);
    }
    set_bits(m, who, Field::UNIT_FIELD_FLAGS, (to & cannot_act) != 0 ? flag::stunned : 0U, flag::stunned);
}

struct Controls // of its auras, that act
{
    std::uint8_t holds = 0; // Hold
    std::uint32_t flags = 0;
    std::uint32_t flags_2 = 0;
    std::uint32_t states = 0;
    Drive drive = Drive::none;
    std::uint64_t by = 0; // whom it flees
};

Controls controls_of(MapCopy const& m, entt::entity who)
{
    constexpr std::uint8_t frost = 0x10; // a bit for each school
    constexpr std::int32_t shield = 19;  // a mechanic
    Controls out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !acts(m, who, aura, *spell))
            continue;
        for (std::size_t i = 0; i < spell->effect_aura.size(); ++i)
        {
            if ((aura.effects >> i & 1U) == 0)
                continue;
            switch (spell->effect_aura.at(i))
            {
            case aura_kind::stuns:
            case aura_kind::roots:
                out.holds |= bit(spell->effect_aura.at(i) == aura_kind::stuns ? Hold::stun : Hold::root);
                out.states |= (spells::schools_of(*spell) & frost) != 0 ? frozen : 0U;
                break;
            case aura_kind::frightens:
                out.flags |= flag::fleeing;
                if (out.drive != Drive::wanders)
                    out.drive = Drive::flees;
                out.by = aura.caster; // the last one
                break;
            case aura_kind::confuses:
                out.flags |= flag::confused;
                out.drive = Drive::wanders;
                break;
            case aura_kind::silences: out.flags |= flag::silenced; break;
            case aura_kind::pacifies: out.flags |= flag::pacified; break;
            case aura_kind::pacifies_and_silences: out.flags |= flag::pacified | flag::silenced; break;
            case aura_kind::immune_to_mechanic:
                out.states |= m.shared().version == link::Expansion::tbc && spell->effect_misc_value.at(i) == shield ? not_shielded : 0U;
                break;
            case aura_kind::disarms: out.flags |= flag::disarmed; break;
            case aura_kind::disarms_other_hand: out.flags_2 |= flag_2::other_hand_disarmed; break;
            case aura_kind::disarms_ranged: out.flags_2 |= flag_2::ranged_disarmed; break;
            default: break;
            }
        }
    }
    return out;
}

// What it casts, or channels, that it may not any more.
bool stop_what_it_casts(MapCopy& m, entt::entity who, bool all, bool silenced)
{
    auto const* const cast = m.registry().try_get<Cast>(who);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    return spell != nullptr && (all || (silenced && spell->prevention_type == spells::prevention::silence)) &&
           stop_casting(m, who, spells::CastResult::interrupted);
}

// Half of those that were to break had, by the level of who they held: 3.x, players and monsters. Between two, a straight line.
struct Borne
{
    std::uint8_t level = 0;
    float damage = 0;
};
constexpr std::array borne{Borne{1, 30}, Borne{35, 300}, Borne{40, 540}, Borne{59, 1100}, Borne{65, 2300}, Borne{70, 2700}, Borne{80, 3200}};

float borne_at(std::uint8_t level)
{
    auto const above = std::ranges::find_if(borne, [&](Borne const& one) { return one.level >= level; });
    if (above == borne.begin())
        return borne.front().damage;
    if (above == borne.end())
        return borne.back().damage;
    auto const below = std::prev(above);
    return std::lerp(below->damage, above->damage, static_cast<float>(level - below->level) / static_cast<float>(above->level - below->level));
}

// Its client's row: it is told of the damage of spells and ticks, and has no charges that would count them.
bool listens_to_damage(gamedata::Spell const& spell) noexcept
{
    constexpr auto damage = spells::proc_event::take_tick | spells::proc_event::take_harmful_spell;
    return spell.proc_charges == 0 && (spell.proc_type_mask & damage) != 0 && std::ranges::any_of(spell.effect_aura, [](std::uint16_t kind) {
        return kind == aura_kind::frightens || kind == aura_kind::confuses || kind == aura_kind::stuns || kind == aura_kind::roots || kind == aura_kind::pacifies_and_silences;
    });
}

// --- With its player ---

// Its client forgot, with the map it left.
void land(MapCopy& m, entt::entity who)
{
    auto by = controls_of(m, who).holds;
    if (life_of(m, who) == Life::dead)
        by |= bit(Hold::death);
    m.registry().emplace<Holds>(who, by);
    set_bits(m, who, Field::UNIT_FIELD_FLAGS, (by & cannot_act) != 0 ? flag::stunned : 0U, flag::stunned);
    if (by != 0)
        root_at_once(m, who);
}

void arrive(MapCopy& m, entt::entity who)
{
    if (m.registry().get<Holds>(who).by != 0)
        order_root(m, who, true);
    refresh_drive(m, who);
}

} // namespace

void hold(MapCopy& m, entt::entity who, Hold why, bool on)
{
    if (auto const* const its = m.registry().try_get<Holds>(who))
        change(m, who, static_cast<std::uint8_t>(on ? its->by | bit(why) : its->by & ~bit(why)), true);
}

void forget_hold(MapCopy& m, entt::entity who, Hold why)
{
    if (auto const* const its = m.registry().try_get<Holds>(who))
        change(m, who, static_cast<std::uint8_t>(its->by & ~bit(why)), false);
}

bool may_turn(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Holds>(who);
    return its != nullptr && its->by == bit(Hold::root);
}

void refresh_controls(MapCopy& m, entt::entity who)
{
    constexpr std::uint8_t of_auras = bit(Hold::stun) | bit(Hold::root);
    auto now = controls_of(m, who);
    if (auto const* const its = m.registry().try_get<Holds>(who)) // else it is not on its map yet: land()
    {
        auto const flags = m.get(who, Field::UNIT_FIELD_FLAGS);
        bool const all = (now.holds & ~its->by & bit(Hold::stun)) != 0 || (now.flags & ~flags & (flag::fleeing | flag::confused)) != 0;
        bool const silenced = (now.flags & ~flags & flag::silenced) != 0;
        if ((all || silenced) && stop_what_it_casts(m, who, all, silenced))
            now = controls_of(m, who); // the end of a channel takes auras away, and may have settled this one
        change(m, who, static_cast<std::uint8_t>((m.registry().get<Holds>(who).by & ~of_auras) | now.holds), true);
    }
    set_bits(m, who, Field::UNIT_FIELD_FLAGS, now.flags, flag::of_auras);
    if (client::present(Field::UNIT_FIELD_FLAGS_2))
        set_bits(m, who, Field::UNIT_FIELD_FLAGS_2, now.flags_2, flag_2::other_hand_disarmed | flag_2::ranged_disarmed);
    set_bits(m, who, Field::UNIT_FIELD_AURASTATE, now.states, frozen | not_shielded);
}

void refresh_drive(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Holds>(who) || is_on_the_road(m, who) || is_flying(m, who)) // once it landed
        return;
    auto const now = controls_of(m, who);
    drive(m, who, now.drive, now.by);
}

bool is_held(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Holds>(who);
    return its != nullptr && its->by != 0;
}

std::uint8_t disarmed_hands(MapCopy const& m, entt::entity who)
{
    std::uint8_t out = (m.get(who, Field::UNIT_FIELD_FLAGS) & flag::disarmed) != 0 ? 1 : 0;
    if (!client::present(Field::UNIT_FIELD_FLAGS_2))
        return out;
    auto const more = m.get(who, Field::UNIT_FIELD_FLAGS_2);
    out |= (more & flag_2::other_hand_disarmed) != 0 ? 2U : 0U;
    out |= (more & flag_2::ranged_disarmed) != 0 ? 4U : 0U;
    return out;
}

std::uint32_t damage_it_bears(MapCopy& m, entt::entity on, gamedata::Spell const& spell)
{
    if (!listens_to_damage(spell))
        return 0;
    auto const middle = borne_at(level_of(m, on)) * static_cast<float>(m.shared().game.of(rules::Rule::combat_break_damage));
    return std::max(static_cast<std::uint32_t>(std::lround(middle * (0.5F + roll(m)))), 1U); // from half to half as much again
}

std::vector<std::uint32_t> worn_through(MapCopy& m, entt::entity who, std::uint32_t damage, std::uint32_t by)
{
    std::vector<std::uint32_t> out;
    if (damage == 0)
        return out;
    for (auto& aura : m.registry().get<Auras>(who).all)
    {
        if (aura.bears == 0 || (by != 0 && aura.spell == by))
            continue;
        if (damage >= aura.bears)
            out.push_back(aura.id);
        else
            aura.bears -= damage;
    }
    return out;
}

void controls(Subjects& to)
{
    to.lands(&land);
    to.arrived(&arrive);
}

} // namespace cm::map::world
