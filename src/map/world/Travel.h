// SPDX-License-Identifier: MIT
// To send a player elsewhere: its home, a portal, a graveyard, a command. One function for all, that says at once whether it goes.
//
//     if (send_to(m, who, {.map = 1, .place = {x, y, z, o}}) == Sent::yes)
//
//   on its own map    it is there when send_to() comes back, and its client, told, says when it is too: what it says of its movements until
//                     then is of the old place. No loading screen
//   on another        it is still here when send_to() comes back, and until this turn, or the next one between two, is over. Then it is on the
//                     road: its client shows a loading screen and is told nothing of the new world. Once that one says it is ready, the
//                     player arrives, as another entity
//
// On the road, a player is on a map of its own, that is already where it goes: whoever asks for its state, its facts, its session finds it there
// as anywhere else, and it is saved there. It is seen by nobody, and no turn is run there: nothing falls due, no time goes by. Of what its
// client says, only what was registered so is heard. What goes with it from one map to another: Subjects.h.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

struct Passage // by a ship that goes there itself: Aboard.h
{
    std::uint32_t ship = 0; // its kind: its client shows the loading screen of its way
    Place on;               // where one is aboard: the client is told that, and no place of the world
};
struct Destination
{
    std::uint32_t map = 0;
    Place place;
    std::optional<Passage> by{};
};

enum class Sent : std::uint8_t
{
    yes,
    no_such_map,
    an_instance, // there are none yet
    no_such_place, // out of any map
    on_its_way,  // already, to another map
};

// Not in Step::send. When the answer is no, the player was told why, nothing else changed, and it may be asked again.
Sent send_to(MapCopy& m, entt::entity who, Destination const& to);

[[nodiscard]] bool is_on_the_road(MapCopy const& m, entt::entity who);
// How long it was, the last time: from the old map to the new one, or until now. 0 when it never was. What is counted in time of the world, and
// was kept as an hour to come, ends that much later.
[[nodiscard]] Clock::duration time_on_the_road(MapCopy const& m, entt::entity who);
// It was moved on its map, and its client is not there yet.
[[nodiscard]] bool is_landing(MapCopy const& m, entt::entity who);

// --- For World.cpp ---

[[nodiscard]] MapCopy& map_of(Shared& shared, MapKey key); // made when there is none
// Its client is told all it needs, and given its player.
enum class Entry : std::uint8_t
{
    login,
    from_another_map,
};
void appear(MapCopy& m, entt::entity who, Entry entry);
// Those who are to leave for another map do. Between two times of a turn: maps may come and go.
void depart_all(Shared& shared);
// Those whose client was too long to say that it is ready.
[[nodiscard]] std::vector<Guid> lost_on_the_road(Shared const& shared);

} // namespace cm::map::world
