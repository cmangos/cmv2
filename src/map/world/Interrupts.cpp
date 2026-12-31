// SPDX-License-Identifier: MIT
#include "map/world/Interrupts.h"

#include "game/client/packets/Combat.h"
#include "game/spells/Attributes.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Recoveries.h"
#include "map/world/Sight.h"

#include <vector>

namespace cm::map::world
{

using client::Opcode;

bool interrupt(MapCopy& m, entt::entity by, entt::entity on, gamedata::Spell const& with)
{
    auto const* const cast = m.registry().try_get<Cast>(on);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    if (spell == nullptr || (spell->interrupt_flags & spells::interrupt::by_a_spell) == 0 || spell->prevention_type != spells::prevention::silence)
        return false;
    m.send(watchers(m, on, true), Opcode::SMSG_SPELLLOGEXECUTE,
        client::write_interruption({.target = m.ref(on).guid, .caster = m.ref(by).guid, .spell = with.id, .stopped = spell->id}));
    auto const schools = spells::schools_of(*spell);
    stop_casting(m, on, spells::CastResult::dont_report);

    auto const ms = spells::duration(magic(m)->spells, with, caster_of(m, by, with)).value_or(0);
    if (ms == 0)
        return true;
    auto& its = cooldowns_of(m, on);
    auto const now = time_of(m.now());
    std::vector<client::SpellCooldown> closed;
    for (auto const& row : m.registry().get<Character>(on).rows.character_spell)
        if (auto const* const one = row.active && !row.disabled ? spell_of(m, static_cast<std::uint32_t>(row.spell_id)) : nullptr;
            one != nullptr && !spells::is_passive(*one) && one->prevention_type == spells::prevention::silence && (spells::schools_of(*one) & schools) != 0 &&
            its.left(*one, 0, one->category, now) < spells::Time{ms}) // what takes longer to come back goes on so
            closed.push_back({.spell = one->id, .ms = ms});
    its.lock_schools(schools, now + ms);
    if (!closed.empty())
        m.send(on, Opcode::SMSG_SPELL_COOLDOWN, client::write_spell_cooldowns(m.ref(on).guid, client::cooldown_flag::begins, closed));
    return true;
}

} // namespace cm::map::world
