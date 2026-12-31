// SPDX-License-Identifier: MIT
// A duel between two players: a spell asks for it (its effect 83), and sets a flag between them.
//
//   asked      the other's client accepts or refuses. Not in a city, nor where one of the two is asked already
//   accepted   three seconds are counted
//   fought     they may strike each other, and nobody else. Beyond 50 yards from the flag, ten seconds to come back within 40
//   over       one was struck down, gave up, or fled; or it was called off before it began. The harm they did each other is taken away
#pragma once

#include "game/spells/CastResult.h"
#include "map/world/MapCopy.h"

#include <functional>

namespace cm::map::world
{

// Whom one may not ask for a duel now, or where: none, it may.
[[nodiscard]] spells::CastResult duel_refusal(MapCopy const& m, entt::entity who, entt::entity whom);
void ask_for_a_duel(MapCopy& m, entt::entity who, entt::entity whom); // duel_refusal() was none
[[nodiscard]] bool are_fighting(MapCopy const& m, entt::entity one, entt::entity other);
// One was asked for and accepted, against whoever it is.
[[nodiscard]] bool is_in_a_duel(MapCopy const& m, entt::entity who);
// By the blow that would kill it (Blows.h), told by `the_blow` when its turn comes: once both know that it is over, and before the winner is named.
void lose_the_duel(MapCopy& m, entt::entity who, std::function<void()> const& the_blow = {});

} // namespace cm::map::world
