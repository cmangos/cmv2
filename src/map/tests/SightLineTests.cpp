// SPDX-License-Identifier: MIT
// A wall between who casts and whom it casts on, in the three versions.
#include "map/tests/WallPlay.h"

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

BOOST_AUTO_TEST_SUITE_END()
