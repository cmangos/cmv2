// SPDX-License-Identifier: MIT
// A spell that repeats itself with the ranged weapon, until it is stopped: a hunter's shot, a wand (its attributes_ex_b 0x20). Only when each shot goes; what it is,
// whether it may be and what it does are for the subject of the spells, that is called back.
//
//   the first    half a second after it is asked, or once a whole time of the weapon went by since the last one, stopped meanwhile or not
//   the others   at the speed of the weapon, haste as for the swings (Swings.h)
//   put off      by a step, and by another spell being cast: half a second after the end of it at the soonest. A wand (its attributes_ex_c 0x400000) is stopped by them
//   refused      by `shoot`, out of range or turned away: in silence, and tried again
//   stopped      by its player, by a target that is gone, dead or may not be struck, by another one that takes its place, by its own death, by leaving
//
// One deadline for who shoots, ten a second from half a second before each shot; nothing for who does not. A swing and a shot do not know of each other: the client
// stops one when it asks for the other.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

struct Shooting
{
    std::uint32_t spell = 0;
    std::uint8_t count = 0; // of the request
    EntityRef on{};
    bool stopped_by_a_step = false; // or by another spell: a wand
    // It is time. False: it could not be, and is tried again. It may do anything, stop_shooting() too.
    bool (*shoot)(MapCopy& m, entt::entity who, entt::entity on, Shooting const& its) = nullptr;
    // It is over, whatever ended it: its client is to be told (SMSG_CANCEL_AUTO_REPEAT).
    void (*over)(MapCopy& m, entt::entity who, Shooting const& its) = nullptr;
};
void begin_shooting(MapCopy& m, entt::entity who, Shooting const& what);
// False: it did not shoot.
bool stop_shooting(MapCopy& m, entt::entity who);
[[nodiscard]] Shooting const* shooting_of(MapCopy const& m, entt::entity who); // null: it does not
// Its characteristics were made again.
void shot_time_changed(MapCopy& m, entt::entity who);

} // namespace cm::map::world
