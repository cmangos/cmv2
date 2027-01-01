// SPDX-License-Identifier: MIT
#include "map/world/Spells.h"

#include "game/spells/Attributes.h"
#include "game/spells/Targets.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"
#include "map/world/Undone.h"

namespace cm::map::world
{

void cast_by_a_spell(MapCopy& m, entt::entity who, std::uint32_t spell, entt::entity on)
{
    auto const* const its = spell_of(m, spell);
    if (its == nullptr || life_of(m, who) != Life::alive)
        return;
    if ((its->attributes_ex_c & spells::attribute_ex_c::off_hand_weapon) != 0 && !armed(m, who).hands[cm::stats::attack::off_hand].held)
        return; // a whirlwind of one weapon
    Cast cast{.spell = spell, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who), .triggered = true};
    if (auto const needed = spells::target_needed(*its); needed.where == spells::Where::target)
    {
        if (needed.side == spells::Side::enemy && !may_strike(m, who, on))
            return;
        cast.on = m.ref(on);
        cast.targets.mask = client::target_flag::unit;
        cast.targets.object = cast.on.guid;
    }
    finish(m, who, cast, *its, true);
}

void cast_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    if (auto const* const its = spell_of(m, spell))
        finish(m, who, {.spell = spell, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who),
            .triggered = true}, *its, true);
}

bool cast_by_a_proc(MapCopy& m, entt::entity who, SetOff const& what)
{
    auto const* const spell = spell_of(m, what.spell);
    if (spell == nullptr)
        return false;
    bool const on_unit = what.on != entt::null && what.on != who;
    if (auto const why = not_done_here(*spell, m.shared().version, on_unit, true, m.shared().tables.get()); !why.empty())
    {
        say_undone(m, *spell, "set off by an aura, " + why);
        return false;
    }
    Cast cast{.spell = spell->id, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who), .triggered = true,
        .by_a_proc = true, .without_a_start = !what.starts, .amount = what.amount};
    if (on_unit)
    {
        cast.on = m.ref(what.on);
        cast.targets.mask = client::target_flag::unit;
        cast.targets.object = cast.on.guid;
    }
    return finish(m, who, cast, *spell, true);
}

} // namespace cm::map::world
