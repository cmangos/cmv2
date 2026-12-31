// SPDX-License-Identifier: MIT
// Casting a spell: asked for, checked, begun, ended, paid, done. What it does then: Effects.h; what stays on someone: Auras.h.
//
//   asked      each request has one answer (game/client/packets/Spells.h says which, by version): refused at once with the first thing that stands in
//              the way (game/spells/Checks.h), or begun
//   refused    too: a spell of which some effect does nothing here yet. It is never done by halves; the log says it once for each spell
//   begun      all who see it are told; who comes to see it meanwhile too. The global cooldown runs from there
//              What its caster has that an action ends (stealth, a feigned death) goes before that is told, and the channel it held
//   stopped    by its player, by a step, by leaving its map; put back by a blow (push_back(), from Blows.h)
//              One that goes with the next swing of the main hand is told, then waits for it (Swings.h), and keeps no other from being cast
//   ended      checked again, then paid, then its recovery begins, then it does what it does
//
// Between two players only; nobody can be harmed but by who may strike it (Fighting.h). Without the client's data, everything is refused.
#pragma once

#include "game/client/packets/Spells.h"
#include "game/spells/CastResult.h"
#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace cm::map::world
{

// Of an item that casts, for the subject of the items: checked there that it may.
struct ByItem
{
    std::uint64_t guid = 0;
    std::uint32_t kind = 0;
    spells::ItemRecovery recovery{};
    std::uint32_t socket = 0; // for a glyph, where it goes
    std::uint64_t used_up = 0; // its number at the store: one of it goes with the cast; 0: it stays
    std::uint64_t charged = 0; // likewise: it stays, with one charge less of that of its spells
    std::uint8_t which = 0;
    bool consumable = false;   // refused when it would give nothing
};
// Its client asked for it: told what became of it. By an item, it need not know it, and it costs nothing. True: it is begun, or done.
bool cast(MapCopy& m, entt::entity who, client::CastRequest const& request, std::optional<ByItem> const& item = {});

[[nodiscard]] bool is_casting(MapCopy const& m, entt::entity who); // or channelling
// False: it cast nothing.
bool stop_casting(MapCopy& m, entt::entity who, spells::CastResult why);
// What the world makes it cast on itself, at once: nothing is checked.
void cast_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell);
// What an aura sets off: at once and for nothing, as cast_by_itself(); but when the client knows what the aura casts, its end alone is told. `on`: entt::null, or whom it is for; the caller looked at
// its side and its life. False: it is not done here, and the log says so once.
struct SetOff
{
    std::uint32_t spell = 0;
    entt::entity on = entt::null;
    std::optional<std::int32_t> amount{}; // of its first effect, instead of what its row says
    bool starts = false; // its start is told too: the client does not know that the aura casts it (measured: 76 spells of 79; of the others, 4 of 513)
};
bool cast_by_a_proc(MapCopy& m, entt::entity who, SetOff const& what);
// What another of its spells makes it cast, likewise: on that unit, when it asks for one. Not by the dead, nor on an enemy that it may not strike.
void cast_by_a_spell(MapCopy& m, entt::entity who, std::uint32_t spell, entt::entity on);
// It was hit while it cast.
void push_back(MapCopy& m, entt::entity who);

// No wall and no hill between them: the one place that says it. Always, where the ground is not known. The doors are not looked at yet.
[[nodiscard]] bool in_line_of_sight(MapCopy const& m, Place const& from, Place const& to);

// Why it cannot be cast here whoever asks, for the log; empty: it can. `tables`: with them, an aura that sets something off is looked at too: it can be cast
// if what it sets off can.
[[nodiscard]] std::string not_done_here(gamedata::Spell const& spell, link::Expansion version, bool on_unit, bool carries, Tables const* tables = nullptr);
// The same of an effect that is an aura which is_handled() leaves out; empty: it sets something off, and that is done here.
[[nodiscard]] std::string not_set_off_here(gamedata::Spell const& spell, std::size_t effect, link::Expansion version, Tables const* tables);

} // namespace cm::map::world
