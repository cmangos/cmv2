// SPDX-License-Identifier: MIT
// A wall, a door between who casts and whom it casts on, in the three versions.
#include "map/tests/WallPlay.h"
#include "map/world/Objects.h"
#include "terrain/ObjectsFile.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using spells::CastResult;

BOOST_AUTO_TEST_SUITE(the_line_of_sight)

BOOST_DATA_TEST_CASE(a_wall_between_two_players, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {id::lesser_heal, id::fortitude});
    play.enter(2, warrior, {}, 10, home_x + 5);
    play.turn(2);
    auto const refused = [&](std::uint32_t what, Guid on) {
        play.told.clear();
        play.cast(1, what, on);
        auto const why = play.names(1) == "SMSG_CAST_RESULT" ? play.refused(1) : -1;
        play.wait(3000ms); // to its end, and what it asks between two
        return why;
    };
    auto const blocked = play.number(CastResult::line_of_sight);
    BOOST_TEST(refused(id::fortitude, 2) == -1); // nothing is known of the ground: it goes
    play.shared_tables->set_terrain(version, walled(version, 5));
    BOOST_TEST(refused(id::fortitude, 2) == blocked);
    BOOST_TEST(refused(id::lesser_heal, 2) == blocked);
    BOOST_TEST(refused(id::fortitude, 1) == -1); // oneself is always seen
    play.shared_tables->set_terrain(version, walled(version, 0.01F)); // a post, and they are not behind it
    play.move(2, home_x + 2);
    play.turn(2);
    BOOST_TEST(refused(id::fortitude, 2) == -1);
}

// Between them, what looks the same: a door, closed or open, or something else.
BOOST_DATA_TEST_CASE(a_door_between_two_players, each_version, version)
{
    constexpr std::uint32_t boards = 411;
    constexpr std::uint32_t gate = 412; // a building
    Play play{version};
    play.enter(1, priest, {id::fortitude});
    play.enter(2, warrior, {}, 10, home_x + 5);
    play.turn(2);
    auto const goes = [&] {
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, play.field(1, Field::UNIT_FIELD_MAXPOWER1), {});
        play.told.clear();
        play.cast(1, id::fortitude, 2);
        bool const refused = play.names(1) == "SMSG_CAST_RESULT";
        if (refused)
            BOOST_TEST(play.refused(1) == play.number(CastResult::line_of_sight));
        play.wait(3000ms);
        return !refused;
    };
    auto const set = [&](std::uint8_t type, std::uint32_t display, std::uint8_t state) {
        auto& m = play.map(1);
        auto const object = world::set_object(m, {.entry = 1, .type = type, .display = display, .name = "Door"}, {home_x + 2.5F, home_y, home_z, 0.1F}, play.entity(1));
        if (version == Expansion::wotlk)
            m.set(object, Field::GAMEOBJECT_BYTES_1, (m.get(object, Field::GAMEOBJECT_BYTES_1) & ~0xFFU) | state, m.by(object));
        else
            m.set(object, Field::GAMEOBJECT_STATE, state, m.by(object));
        return object;
    };
    auto const with = [&](std::uint8_t type, std::uint32_t display, std::uint8_t state) {
        auto const object = set(type, display, state);
        bool const out = goes();
        play.map(1).remove(object);
        return out;
    };
    namespace state = client::object_state;
    BOOST_TEST(with(0, boards, state::closed)); // without the models of the client, as before

    terrain::ModelSource wall;
    wall.groups.push_back({.flags = 0, .box = {}, .vertices = {{0, -5, -1}, {0, 5, -1}, {0, 5, 3}, {0, -5, 3}}, .triangles = {{{0, 1, 2}, true}, {{0, 2, 3}, true}}});
    auto walls = wall;
    walls.building = true;
    for (auto& triangle : walls.groups.front().triangles)
        triangle.see_through = false;
    std::vector<terrain::Display> const displays{{.number = boards, .solid = terrain::Solid::stops, .model = 0, .box = {{0, -5, -1}, {0, 5, 3}}},
        {.number = gate, .solid = terrain::Solid::stops, .model = 1, .box = {{0, -5, -1}, {0, 5, 3}}}};
    play.shared_tables->set_objects(version, terrain::Objects::parse(terrain::objects_bytes(version, {encode(wall), encode(walls)}, displays), version).value());
    BOOST_TEST(!with(0, boards, state::closed));
    BOOST_TEST(with(0, boards, state::open));
    BOOST_TEST(with(0, boards, state::broken));
    for (std::uint8_t const type : std::to_array<std::uint8_t>({1, 3, 5, 6, 8, 19, 23, 29})) // a button, a chest, a banner, a trap, a fire, a mailbox...
        BOOST_TEST(with(type, boards, state::closed), int{type});
    BOOST_TEST(with(0, 9999, state::closed)); // a look the client does not have
    BOOST_TEST(!with(33, gate, state::closed));
    BOOST_TEST(goes());
}

BOOST_AUTO_TEST_SUITE_END()
