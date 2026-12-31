// SPDX-License-Identifier: MIT
// All those a cast reaches when it leaves, and what it does to each: who casts, the unit it is cast on, those of a group (Allies.h).
//
// Each is settled by itself: one may be immune where another is not, one heal of several may be critical. All are in one SMSG_SPELL_GO. Whom it is cast on comes
// first when it is for others too; what it does to who casts is done at once, to each of the others when it gets there: one land_spell() for each.
#pragma once

#include "game/client/packets/Spells.h"
#include "map/world/Effects.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

struct Reaching
{
    std::vector<std::pair<entt::entity, SentSpell>> others;
    std::uint8_t own = 0;    // effects, for who casts: a bit each; not settled here
    bool missed = false;     // the unit it is cast on
};
// `on`: that unit, another than who casts; null: none. `go`: whom it hits and misses, added. `amount`: instead of that of the spell, what set it off said it.
[[nodiscard]] Reaching all_reached(MapCopy& m, entt::entity who, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, bool hostile, bool triggered, client::SpellGo& go,
    std::optional<std::int32_t> amount = {});
// To the others: at the next turn, or after its flight to each.
void send_to_others(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Reaching const& reaching);

} // namespace cm::map::world
