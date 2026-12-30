// SPDX-License-Identifier: MIT
// Casting a spell: asked for, checked, begun, ended, paid, done. What it does then: Effects.h; what stays on someone: Auras.h.
//
//   asked      each request has one answer (game/client/packets/Spells.h says which, by version): refused at once with the first thing that stands in
//              the way (game/spells/Checks.h), or begun
//   refused    too: a spell of which some effect does nothing here yet. It is never done by halves; the log says it once for each spell
//   begun      all who see it are told; who comes to see it meanwhile too. The global cooldown runs from there
//   stopped    by its player, by a step, by leaving its map; put back by a blow (push_back(), for the fight to come)
//   ended      checked again, then paid, then its recovery begins, then it does what it does
//
// Between two players only, and nobody can be harmed yet. Without the client's data, everything is refused.
#pragma once

#include "game/client/packets/Spells.h"
#include "game/spells/Checks.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <memory>

namespace cm::map::world
{

// Of an item that casts, for the subject of the items: checked there that it may.
struct ByItem
{
    std::uint64_t guid = 0;
    std::uint32_t kind = 0;
    spells::ItemRecovery recovery{};
};
// Its client asked for it: told what became of it. By an item, it need not know it, and it costs nothing. True: it is begun, or done.
bool cast(MapCopy& m, entt::entity who, client::CastRequest const& request, std::optional<ByItem> const& item = {});

// What it carries: given by the subject of its items. Without it, a spell that takes something is refused.
struct Carrying
{
    std::unique_ptr<spells::Belongings> its;
};

[[nodiscard]] bool is_casting(MapCopy const& m, entt::entity who); // or channelling
// False: it cast nothing.
bool stop_casting(MapCopy& m, entt::entity who, spells::CastResult why);
// It was hit while it cast.
void push_back(MapCopy& m, entt::entity who);

// No wall between them. Always, until the walls are known: the one place that says it.
[[nodiscard]] bool in_line_of_sight(MapCopy const& m, Place const& from, Place const& to);

// Of its caster, that may be gone: a spell that recovers from the end of its aura does from now on.
void aura_ended(MapCopy& m, std::uint64_t caster, gamedata::Spell const& spell);
// What its auras change of its spells, made again; its client is told what changed.
void refresh_modifiers(MapCopy& m, entt::entity who);

// Why it cannot be cast here whoever asks, for the log; empty: it can.
[[nodiscard]] std::string not_done_here(gamedata::Spell const& spell, link::Expansion version, bool on_unit, bool carries);

} // namespace cm::map::world
