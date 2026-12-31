// SPDX-License-Identifier: MIT
// A spell that repeats itself with the ranged weapon, until it is stopped: a hunter's shot, a wand's (its attributes_ex_b 0x20). It has its own place, beside the
// cast of who shoots (Casts.h): one can shoot and have another spell begun, but not do both at the same instant. As the official servers (measured):
//
//   tried        when it is asked, then as soon as the time of the weapon went by since the last one began, haste as for the swings (Swings.h); each time it
//                cannot be, half a second later. There is no other delay, neither after a step nor after a cast
//   not now      its player is told dont_report, each time: the weapon is not ready, who shoots moves, casts or channels, a wall is between since
//   a reason     said once, then as above: a wall when it is asked, turned away, stunned...
//   over         the reason, then SMSG_CANCEL_AUTO_REPEAT: too far, too near, dead, nothing to shoot
//   it goes      SMSG_SPELL_START, the time to aim (half a second, less by the haste of the weapon; none for the hunter's of 3.3.5a), SMSG_SPELL_GO. The first of
//                them as any cast its player asks for; the others name no request
//   cut          while it aims, by a step or by another spell of who shoots: told as a cast that is stopped, and tried again. For the hunter's, by a spell: dont_report
//   stopped      by its player (CMSG_CANCEL_AUTO_REPEAT_SPELL: the one it aims goes all the same, unless it cancels the cast too), by a target that is gone, dead or
//                may not be struck, by its own death, by leaving. A wand (its channel ends with a step) by a step and by any other spell it casts, too
//
// One deadline for who shoots. A swing and a shot do not know of each other: the client stops one when it asks for the other.
// A blow puts back a wand that aims, as any cast.
#pragma once

#include "game/client/packets/Spells.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

struct Shooting
{
    std::uint32_t spell = 0;
    EntityRef on{};
    std::uint8_t count = 0;  // of the request
    bool asked = true;       // nothing was answered yet
    bool explained = false;  // why it cannot be, since the last one that went
};
// Its client asked for it. False: it is refused, and over.
bool ask_to_shoot(MapCopy& m, entt::entity who, gamedata::Spell const& spell, client::CastRequest const& request, entt::entity on);
// False: it did not shoot. What it aims is stopped as well.
bool stop_shooting(MapCopy& m, entt::entity who);
[[nodiscard]] Shooting const* shooting_of(MapCopy const& m, entt::entity who); // null: it does not
[[nodiscard]] bool is_aiming(MapCopy const& m, entt::entity who);

// It begins another spell, asked by its player: before that is told.
void shots_give_way(MapCopy& m, entt::entity who);
// CMSG_CANCEL_CAST. False: it aims no such one.
bool give_up_the_shot(MapCopy& m, entt::entity who, std::uint32_t spell);
// It was hit.
void put_back_the_shot(MapCopy& m, entt::entity who);

// Its characteristics were made again.
void shot_time_changed(MapCopy& m, entt::entity who);

// A wand's shot is of the school of the wand, that its row does not know: the same spell, of these schools. It stays where it is as long as the map.
[[nodiscard]] gamedata::Spell const& of_schools(MapCopy& m, gamedata::Spell const& spell, std::uint8_t schools);
// As this one shoots it.
[[nodiscard]] gamedata::Spell const& as_shot_by(MapCopy& m, entt::entity who, gamedata::Spell const& spell);

} // namespace cm::map::world
