// SPDX-License-Identifier: MIT
#include "game/spells/Targets.h"

#include "game/spells/Allies.h"
#include "game/spells/Attributes.h"
#include "game/spells/Enemies.h"

namespace cm::spells
{

namespace
{

constexpr std::uint8_t effect_trigger = 64;
constexpr std::uint8_t effect_glyph = 74; // in one's own socket, though its row names an enemy

} // namespace

TargetRule target_rule(std::uint8_t implicit) noexcept
{
    switch (implicit)
    {
    case 0: return {};
    case 1: return {Where::caster, Side::friendly};
    case 5: return {Where::pet, Side::friendly};
    case 27: return {Where::master, Side::friendly};

    case 6: return {Where::target, Side::enemy}; // and those it jumps to
    case 21:
    case 45: return {Where::target, Side::friendly}; // 45: and those its healing jumps to
    case 25: return {Where::target, Side::any};
    case 35: return {Where::target, Side::party};
    case 37: return {Where::target, Side::friendly}; // and the party of that one, whoever it is: the client lets any friend be named
    case 57:
    case 61: return {Where::target, Side::raid}; // 61: and those of its class
    case 77: return {Where::channel, Side::any};

    case 2:
    case 15:
    case 16:
    case 24:
    case 28:
    case 36:
    case 54:
    case 104: return {Where::around, Side::enemy};
    case 3:
    case 29:
    case 30:
    case 31:
    case 59: return {Where::around, Side::friendly};
    case 4: return {Where::around, Side::any};
    case 20:
    case 33:
    case 34: return {Where::around, Side::party};
    case 56:
    case 58: return {Where::around, Side::raid};

    case 23:
    case 26: return {Where::object, Side::any}; // 26: or an item with a lock

    case 9:  // its home
    case 17: // a place the server's data gives
    case 18: // where it was aimed, or stands
    case 22:
    case 32:
    case 39:
    case 41: // the four totems
    case 42:
    case 43:
    case 44:
    case 47:
    case 48:
    case 49:
    case 50:
    case 53:
    case 55:
    case 63: // beside the unit it is cast on
    case 64:
    case 65:
    case 66:
    case 67:
    case 68:
    case 69:
    case 70:
    case 71:
    case 72:
    case 73:
    case 74:
    case 75:
    case 76:
    case 86:
    case 87:
    case 89: return {Where::place, Side::any};
    default: return {Where::unknown, Side::any};
    }
}

TargetRule target_needed(gamedata::Spell const& spell) noexcept
{
    TargetRule needed;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        if (spell.effect[i] == 0 || spell.effect[i] == effect_glyph)
            continue;
        for (auto const implicit : {spell.implicit_target_a[i], spell.implicit_target_b[i]})
        {
            auto const rule = target_rule(implicit);
            // The first that names a side: a unit of any side is good only when nothing else is asked.
            if (rule.where == Where::target && (needed.where != Where::target || needed.side == Side::any))
                needed = rule;
            else if (rule.where == Where::pet && needed.where == Where::nowhere)
                needed = rule;
        }
    }
    return needed;
}

Reach reach_of(gamedata::Spell const& spell, bool on_unit) noexcept
{
    Reach out;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        if (spell.effect[i] == 0)
            continue;
        auto const bit = static_cast<std::uint8_t>(1U << i);
        auto const add = [bit](std::uint8_t& to) { to = static_cast<std::uint8_t>(to | bit); };
        if (spell.effect[i] == effect_glyph)
        {
            add(out.caster);
            continue;
        }
        if (auto const rule = ally_rule(spell, i))
        {
            add(out.allies);
            if (rule.around == AllyRule::Around::target) // it is one of them, wherever the others are
                add(on_unit ? out.target : out.caster);
            else
                add(out.caster);
            continue;
        }
        if (enemies_of(spell, i) != Around::nobody)
        {
            add(out.enemies);
            continue;
        }
        if (ground_of(spell, i) != Around::nobody)
        {
            add(out.ground);
            continue;
        }
        if (jumping_of(spell, i))
        {
            add(on_unit ? out.target : out.caster);
            add(out.jumps);
            continue;
        }
        // Another spell, that who casts sets off where it stands.
        if (spell.effect[i] == effect_trigger && (spell.implicit_target_a[i] == 18 || spell.implicit_target_a[i] == 22) && spell.implicit_target_b[i] == 0)
        {
            add(out.here);
            continue;
        }
        auto const a = target_rule(spell.implicit_target_a[i]);
        auto const b = target_rule(spell.implicit_target_b[i]);
        if (a.where == Where::nowhere && b.where == Where::nowhere)
        {
            add(on_unit ? out.target : out.caster);
            continue;
        }
        for (auto const& rule : {a, b})
            switch (rule.where)
            {
            case Where::nowhere: break;
            case Where::caster: add(out.caster); break;
            case Where::pet: add(out.pet); break;
            case Where::target: add(on_unit ? out.target : out.caster); break;
            case Where::unknown: add(out.unknown); break;
            case Where::master:
            case Where::around:
            case Where::place:
            case Where::object:
            case Where::channel: add(out.world); break;
            }
        // 37 and 61: Allies.h has them but for what is kept around someone, and for the dead.
        auto const spreads = [](std::uint8_t implicit) { return implicit == 37 || implicit == 61; };
        if (spell.effect_chain_targets[i] > 1 || spreads(spell.implicit_target_a[i]) || spreads(spell.implicit_target_b[i]))
            add(out.world);
    }
    return out;
}

CastResult side_refusal(gamedata::Spell const& spell, Aimed const* aimed) noexcept
{
    auto const needed = target_needed(spell);
    if (needed.where != Where::target)
        return CastResult::none;
    if (aimed == nullptr)
        return CastResult::bad_implicit_targets;
    if (aimed->itself && (spell.attributes_ex & attribute_ex::not_on_caster) != 0)
        return CastResult::bad_targets;
    bool const dead_too = (spell.attributes_ex_b & attribute_ex_b::dead_target) != 0;
    auto const good = [&] {
        switch (needed.side)
        {
        case Side::any: return true;
        case Side::enemy: return aimed->attackable;
        case Side::friendly: return aimed->helpable;
        case Side::party: return aimed->helpable && aimed->in_party;
        case Side::raid: return aimed->helpable && aimed->in_raid;
        }
        return false;
    }();
    if (!aimed->alive && !dead_too)
        return CastResult::targets_dead;
    return good ? CastResult::none : CastResult::bad_targets;
}

} // namespace cm::spells
