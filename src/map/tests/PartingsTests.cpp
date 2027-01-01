// SPDX-License-Identifier: MIT
// Who leaves the sight of another: gone from the map, or only out of range; and the meeting stones, that nobody waits at.
#include "map/tests/Partings.h"
#include "map/tests/SpellsPlay.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

// What 1 was told of 2 since the last clear(): x it is no more, - it is out of range.
std::string told_of_2(Play const& play)
{
    std::string out;
    for (auto const& one : play.told)
        if (one.session == 101 && one.opcode == Opcode::SMSG_DESTROY_OBJECT && destroyed(one.body) == 2)
            out += 'x';
        else if (auto const blocks = client::read_update_blocks(one.body); one.session == 101 && one.opcode == Opcode::SMSG_UPDATE_OBJECT && blocks)
            out += std::string(static_cast<std::size_t>(std::ranges::count(blocks->out_of_range, 2U)), '-');
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(partings)

// As the official servers: who leaves for another map is destroyed; who is sent elsewhere on the same one is out of range.
BOOST_DATA_TEST_CASE(gone_from_the_map_is_not_out_of_range, each_version, version)
{
    Play play{version};
    auto const from_here = [&](std::string const& how) {
        play.enter(2, priest);
        play.turn();
        play.told.clear();
        play.type(2, how);
        play.turn();
    };
    play.enter(1, priest);
    from_here(std::format(".go {} {} {}", home_x + 1000, home_y, home_z));
    BOOST_TEST(told_of_2(play) == "-");
    from_here(".go 100 200 30 1");
    BOOST_TEST(told_of_2(play) == "x");
    from_here(".gps");
    BOOST_TEST(told_of_2(play).empty());
    play.world->remove(2);
    BOOST_TEST(told_of_2(play) == "x"); // at once
    play.turn();
    BOOST_TEST(told_of_2(play) == "x"); // and once
    play.told.clear();
    play.enter(2, priest);
    play.world->remove(2); // before anyone knew
    play.turn();
    BOOST_TEST(told_of_2(play).empty());
}

// Asked at each entry; without an answer the eye at the minimap stays as it was.
BOOST_DATA_TEST_CASE(nobody_waits_at_a_meeting_stone, each_version, version)
{
    Play play{version};
    play.enter(1, priest);
    play.told.clear();
    play.say(1, Opcode::CMSG_MEETINGSTONE_INFO);
    std::vector<Bytes> answers;
    for (auto const& one : play.told)
        answers.push_back(one.body);
    std::vector<Bytes> expected;
    if (version != Expansion::wotlk) // it has none
        expected.push_back({0, 0, 0, 0, static_cast<std::uint8_t>(version == Expansion::classic ? 5 : 6)});
    BOOST_TEST((answers == expected));
}

BOOST_AUTO_TEST_SUITE_END()
