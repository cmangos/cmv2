// SPDX-License-Identifier: MIT
// How the players move. A movement is told to those who see it as soon as it is read, at the time its client gave, brought to our clock: the
// others' clients replay the time between two movements, not the time they come. The difference between the two clocks is taken again only
// after a stand. The first movement after one is held a moment: Retention.h.
#pragma once

#include "game/client/packets/Movement.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

struct Motion
{
    client::MovementInfo last; // at its client's time
    bool moved = false;        // it said one
    bool still = true;
    std::uint32_t delta = 0;   // our clock less its client's
    std::uint32_t told_ms = 0; // the time of the last one, as the others know it
    Clock::time_point heard{}; // when it said the last one
    Place ground;              // where it last stood on it: it is saved there
    float top = 0;             // how high it was since
};

// As one who comes now must know it: its last movement, on the same clock as those that follow.
[[nodiscard]] client::MovementInfo motion_now(MapCopy const& m, entt::entity who);
// What its client says it does, checked. Told to the others as `told`, or not.
void move(MapCopy& m, entt::entity who, client::MovementInfo info, client::Opcode told, bool relayed);
// What comes to it of itself, whatever it does: it goes on through a teleport.
void keep_mode(MapCopy& m, entt::entity who, std::uint32_t flag, bool on);
// A fall, if it is falling, begins here.
void falls_from_here(MapCopy& m, entt::entity who);
// Dead when its client comes: as if it had said it stands rooted.
void root_at_once(MapCopy& m, entt::entity who);
// It stands where its last movement put it, whatever its client says.
void halt(MapCopy& m, entt::entity who);
// It is brought there, by a way that all who see it know, its own client too: nobody is told.
void carry(MapCopy& m, entt::entity who, Place const& place);
// It stands there from now on; those who see it are told, its own client is not. How it is then.
client::MovementInfo set_down(MapCopy& m, entt::entity who, Place const& place);

} // namespace cm::map::world
