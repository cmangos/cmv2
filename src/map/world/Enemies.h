// SPDX-License-Identifier: MIT
// Whom a spell for several enemies reaches, among those who are here, and whom it jumps to: game/spells/Enemies.h says where to look, the world who is there.
//
// An enemy is whoever may_strike() says (Fighting.h), and nobody else is asked: for now the other one of a duel. The other side and the creatures will come in
// there; what is asked of them here is what every unit has. A friend, for a healing: may_help() (Allies.h).
//
// Looked for when the spell leaves, once, by the cells of the map. First the distance, then who may be struck, and the walls at last: they cost the most.
#pragma once

#include "game/spells/Enemies.h"
#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/Allies.h"
#include "map/world/MapCopy.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cm::map::world
{

// What SMSG_SPELL_GO can name, a byte: two places left for who casts and for whom it is cast on.
inline constexpr std::size_t most_reached = 253;

struct Leaves // a spell, as it is about to
{
    entt::entity caster = entt::null;
    entt::entity on = entt::null; // the unit it is cast on, another than who casts; null: none
    gamedata::Spell const& spell;
    spells::Caster const& how;
    std::optional<Place> place{}; // where it was aimed
    bool triggered = false;       // by another spell, by the world
    std::optional<std::int32_t> amount{}; // of its first effect, instead of what its row says: what set it off said it
};

// Whether walls stop it.
[[nodiscard]] bool looks(gamedata::Spell const& spell, bool triggered) noexcept;
// The living that `by` may strike within `radius` of there, by GUID. `seen`: from there.
[[nodiscard]] std::vector<entt::entity> enemies_within(MapCopy const& m, entt::entity by, Place const& at, float radius, bool seen);
// Where that is, for this one; nothing: there is no such place.
[[nodiscard]] std::optional<Place> middle_of(MapCopy const& m, Leaves const& it, spells::Around around);

// Around, in front; by GUID.
[[nodiscard]] std::vector<Reached> enemies_reached(MapCopy const& m, Leaves const& it);

struct Jump
{
    entt::entity to = entt::null;
    double left = 1; // of its amount
};
struct Jumps
{
    std::vector<Jump> all; // after the first one, in their order
    std::uint8_t effects = 0; // a bit each
    bool heals = false;
};
// From the unit it is cast on, or who casts.
[[nodiscard]] Jumps jumps_of(MapCopy const& m, Leaves const& it);

} // namespace cm::map::world
