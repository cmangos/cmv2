// SPDX-License-Identifier: MIT
// What a spell is to do to someone, once it gets there: on another than who casts, at the next turn of the server; what flies, when it arrives. What was
// settled at its departure goes with it.
//
// It lands on who it was sent to, on the same map, if:
//   - who cast it is still there, dead or not
//   - whom it is for is there, and as it was: alive if it lived, dead if it did not
//   - and, for one that harms, who cast it may still strike it: a duel may be over meanwhile
// Else it is lost, and nothing is said. The rest (immune, resisted, a shield, a spell that the tables have no more) is looked at by who lands it.
//
// Two that arrive in the same turn go by their time, then by the GUID of whom they are for, then as they were sent.
#pragma once

#include "game/client/packets/Spells.h"
#include "map/world/Blows.h"
#include "map/world/MapCopy.h"

#include <array>
#include <cstdint>
#include <optional>

namespace cm::map::world
{

struct SentSpell
{
    std::uint32_t spell = 0;
    std::uint8_t effects = 0; // of the spell, that are for who it goes to: a bit each
    std::array<std::int32_t, 3> amounts{}; // by effect
    double damage = 0;        // of all those that harm at once: one blow
    std::uint8_t level = 1;   // of who cast it
    std::uint8_t points = 0;  // of combo, that it was cast with
    bool critical = false;
    bool harmful = true;
    bool by_a_proc = false;
    bool flies = false;       // its auras come before its damage; else each effect in its turn
    std::optional<client::Miss> missed{}; // it does nothing then, but to be heard of
    std::uint32_t socket = 0; // of a glyph
    std::uint8_t schools = 0; // when its row does not say them: a wand's (Shots.h); 0: it does
    FromCast from{};
};
using Land = void (*)(MapCopy& m, entt::entity from, entt::entity on, SentSpell const& sent);
// `at` now or before: at the next turn.
void send_later(MapCopy& m, entt::entity from, entt::entity on, Clock::time_point at, SentSpell const& sent, Land land);
[[nodiscard]] std::size_t on_their_way_to(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
