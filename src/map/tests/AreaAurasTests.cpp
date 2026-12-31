// SPDX-License-Identifier: MIT
// The auras that one lends to its group: who has them, when they come, when they go. In the three versions.
#include "map/tests/GroupPlay.h"

#include "map/world/Travel.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using Guids = std::vector<Guid>;

namespace
{

Guids with(Raid& play, std::uint32_t what, Guid caster = 1)
{
    Guids out;
    for (Guid const who : {1U, 2U, 3U, 4U, 5U})
        if (std::ranges::any_of(play.map(who).registry().get<world::Auras>(play.entity(who)).all, [&](auto const& aura) { return aura.spell == what && aura.caster == caster; }))
            out.push_back(who);
    return out;
}
// 1 lends the first one to all it can.
Guids lends(Raid& play)
{
    play.cast(1, id::devotion);
    play.turn();
    return with(play, id::devotion);
}

} // namespace

BOOST_AUTO_TEST_SUITE(lent_auras)

BOOST_DATA_TEST_CASE(to_the_party_or_to_the_raid, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Raid play{version};
    auto const before = play.field(2, Field::UNIT_FIELD_STAT0);
    BOOST_TEST(lends(play) == (wotlk ? Guids{1, 2, 3, 4} : Guids{1, 2}), boost::test_tools::per_element());
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == before + 10);
    BOOST_TEST(!play.map(2).registry().get<world::Auras>(play.entity(2)).all.back().lasts.has_value());
    // The other one, too; then the first one ends, for all.
    play.cast(1, id::retribution);
    play.turn();
    BOOST_TEST(with(play, id::retribution) == (wotlk ? Guids{1, 2, 3, 4} : Guids{1, 2}), boost::test_tools::per_element());
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::devotion);
    BOOST_TEST(with(play, id::devotion).empty()); // at once
    BOOST_TEST(with(play, id::retribution).size() == (wotlk ? 4U : 2U));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == before);
}

BOOST_DATA_TEST_CASE(alone, each_version, version)
{
    Raid play{version};
    play.world->set_group(1, 0, 0, false);
    BOOST_TEST(lends(play) == Guids{1}, boost::test_tools::per_element());
}

// Who comes near waits for the beat of who lends it; who goes away keeps it until its own.
BOOST_DATA_TEST_CASE(near_and_far, each_version, version)
{
    Raid play{version};
    play.stand(2, 30.5F);
    BOOST_TEST(!std::ranges::contains(lends(play), Guid{2}));
    play.stand(2, 30);
    play.wait(4600ms);
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.wait(200ms);
    BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.stand(2, 30.5F);
    play.wait(4500ms);
    BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.wait(300ms);
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.wait(15s); // and it does not come back
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.stand(2, 1);
    play.wait(4900ms);
    BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}));
}

BOOST_DATA_TEST_CASE(who_leaves_the_group, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    {
        Raid play{version};
        lends(play);
        play.world->set_group(2, 0, 0, false);
        BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2})); // at once
        play.world->set_group(2, 21, 0, false);
        play.wait(4900ms);
        BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}));
        play.world->set_group(2, 21, 1, false); // another party of the raid
        BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}) == wotlk);
    }
    Raid play{version};
    lends(play);
    play.world->set_group(1, 0, 0, false); // who lends it
    BOOST_TEST(with(play, id::devotion) == Guids{1}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(who_dies, each_version, version)
{
    Raid play{version};
    lends(play);
    world::die(play.map(2), play.entity(2));
    play.turn();
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.wait(10s);
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2}));
    world::revive(play.map(2), play.entity(2), {.health = 100});
    play.wait(4900ms);
    BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}));
    world::die(play.map(1), play.entity(1)); // it keeps its own, and lends it no more
    play.turn();
    BOOST_TEST(with(play, id::devotion) == Guids{1}, boost::test_tools::per_element());
    play.wait(10s);
    BOOST_TEST(with(play, id::devotion) == Guids{1}, boost::test_tools::per_element());
    world::revive(play.map(1), play.entity(1), {.health = 100});
    play.turn();
    BOOST_TEST(std::ranges::contains(with(play, id::devotion), Guid{2}));
}

// Neither kept nor taken elsewhere; its own is, and is lent there.
BOOST_DATA_TEST_CASE(who_leaves_the_map, each_version, version)
{
    Raid play{version};
    lends(play);
    BOOST_TEST(play.state(2).rows.character_aura.empty());
    BOOST_TEST(play.state(1).rows.character_aura.size() == 1U);
    BOOST_REQUIRE((world::send_to(play.map(2), play.entity(2), {.map = 1, .place = {5, 6, 7, 0}}) == world::Sent::yes));
    play.turn();
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{2}));
    play.say(2, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_REQUIRE((world::send_to(play.map(1), play.entity(1), {.map = 1, .place = {5, 6, 7, 0}}) == world::Sent::yes));
    play.turn();
    BOOST_TEST(!std::ranges::contains(with(play, id::devotion), Guid{3}));
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST(with(play, id::devotion) == (Guids{1, 2}), boost::test_tools::per_element());
    play.world->remove(1);
    play.turn();
    BOOST_TEST(!world::has_aura(play.map(2), play.entity(2), id::devotion));
}

// The same of two of them: one acts, and it does not change at each beat.
BOOST_DATA_TEST_CASE(two_lend_the_same, each_version, version)
{
    Raid play{version};
    play.world->set_group(3, 21, 0, false); // it has it of the two
    auto const before = play.field(1, Field::UNIT_FIELD_STAT0);
    auto const of_3 = play.field(3, Field::UNIT_FIELD_STAT0);
    lends(play);
    play.cast(2, id::devotion);
    play.turn(2);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == before + 10);
    int changes = 0;
    auto const put = world::listen<world::AuraPut>(play.map(1), [&](world::MapCopy&, world::AuraPut const&) { ++changes; });
    play.wait(20s);
    BOOST_TEST(changes == 0);
    BOOST_TEST(play.field(3, Field::UNIT_FIELD_STAT0) == of_3 + 10);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == before + 10);
}

BOOST_AUTO_TEST_SUITE_END()
