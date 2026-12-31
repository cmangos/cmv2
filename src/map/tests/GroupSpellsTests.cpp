// SPDX-License-Identifier: MIT
// The spells for a party, for a raid, for a class in it: whom they reach, in the three versions.
#include "map/tests/GroupPlay.h"

#include "game/client/packets/Objects.h"
#include "map/world/Fighting.h"
#include "map/world/Travel.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using Guids = std::vector<Guid>;

namespace
{

Guids here(Raid& play, Guid of)
{
    Guids out;
    for (auto const& one : world::group_here(play.map(of), play.entity(of)))
    {
        BOOST_TEST((play.map(of).find(one.guid) == one.entity));
        out.push_back(static_cast<Guid>(one.guid));
    }
    return out;
}
// `on` 0: it names nobody.
Guids reached(Raid& play, std::uint32_t what, Guid on = 0)
{
    auto& m = play.map(1);
    auto const& spell = *world::spell_of(m, what);
    spells::Caster how;
    how.level = 60;
    Guids out;
    for (auto const& one : world::allies_reached(m, play.entity(1), on == 0 ? entt::entity{entt::null} : play.entity(on), spell, how, false))
        out.push_back(static_cast<Guid>(m.ref(one.who).guid));
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(group_spells)

BOOST_AUTO_TEST_CASE(the_group_that_is_here)
{
    Raid play{Expansion::wotlk};
    auto const all = Guids{1, 2, 3, 4};
    BOOST_TEST(here(play, 3) == all, boost::test_tools::per_element());
    BOOST_TEST(here(play, 5).empty());
    auto& m = play.map(1);
    BOOST_TEST(world::same_subgroup(m, play.entity(3), play.entity(4)));
    BOOST_TEST(!world::same_subgroup(m, play.entity(1), play.entity(4)));
    BOOST_TEST(world::same_group(m, play.entity(1), play.entity(4)));
    BOOST_TEST(!world::same_group(m, play.entity(1), play.entity(5)));
    play.world->set_group(4, 21, 0, false); // moved: there once
    BOOST_TEST(here(play, 1) == all, boost::test_tools::per_element());
    BOOST_TEST(world::same_subgroup(m, play.entity(1), play.entity(4)));
    play.world->set_group(2, 0, 0, false);
    BOOST_TEST(here(play, 2).empty());
    BOOST_TEST(here(play, 1) == (Guids{1, 3, 4}), boost::test_tools::per_element());
    play.world->set_group(2, 22, 0, true); // another one
    BOOST_TEST(here(play, 2) == Guids{2}, boost::test_tools::per_element());
    play.world->remove(3);
    BOOST_TEST(here(play, 1) == (Guids{1, 4}), boost::test_tools::per_element());
    for (Guid const who : {1U, 4U})
        play.world->set_group(who, 0, 0, false); // it is no more
    BOOST_TEST(here(play, 1).empty());
}

// On another map, it is of the group still, with those who are there.
BOOST_AUTO_TEST_CASE(one_goes_to_another_map)
{
    Raid play{Expansion::wotlk};
    BOOST_REQUIRE((world::send_to(play.map(2), play.entity(2), {.map = 1, .place = {5, 6, 7, 0}}) == world::Sent::yes));
    play.turn();
    BOOST_TEST(here(play, 1) == (Guids{1, 3, 4}), boost::test_tools::per_element());
    play.world->set_group(2, 21, 1, false); // on its way
    play.say(2, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(here(play, 2) == Guids{2}, boost::test_tools::per_element());
    BOOST_TEST(world::group_here(play.map(2), play.entity(2))[0].subgroup == 1);
    BOOST_REQUIRE((world::send_to(play.map(2), play.entity(2), {.map = 0, .place = {home_x, home_y, home_z, 0}}) == world::Sent::yes));
    play.turn();
    play.say(2, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(here(play, 1) == (Guids{1, 2, 3, 4}), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(two_parties_of_a_raid, each_version, version)
{
    Raid play{version};
    bool const wotlk = version == Expansion::wotlk;
    Guids const first{1, 2};
    Guids const second{3, 4};
    Guids const all{1, 2, 3, 4};
    // A whole raid in 3.3.5a; before it, the party of whom it is cast on.
    for (auto const what : {id::prayer, id::gift})
    {
        BOOST_TEST(reached(play, what, 2) == (wotlk ? all : first), boost::test_tools::per_element());
        BOOST_TEST(reached(play, what, 3) == (wotlk ? all : second), boost::test_tools::per_element());
    }
    BOOST_TEST(reached(play, id::shout) == (wotlk ? all : first), boost::test_tools::per_element());
    // The party of who casts; in 3.3.5a, of whom it is cast on, who may be of none.
    BOOST_TEST(reached(play, id::heals_them, 4) == (wotlk ? second : first), boost::test_tools::per_element());
    if (wotlk)
        BOOST_TEST(reached(play, id::heals_them, 5) == Guids{5}, boost::test_tools::per_element());
    // Of the class of whom it is cast on, in the whole raid. 5 is a warrior too.
    BOOST_TEST(reached(play, id::blessing, 2) == (Guids{2, 3}), boost::test_tools::per_element());
    BOOST_TEST(reached(play, id::blessing, 4) == (Guids{1, 4}), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(without_a_group, each_version, version)
{
    Raid play{version};
    play.world->set_group(1, 0, 0, false);
    for (auto const what : {id::prayer, id::gift, id::shout, id::heals_them, id::blessing})
        BOOST_TEST(reached(play, what, 0) == Guids{1}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(half_a_yard_too_far, each_version, version)
{
    Raid play{version};
    auto const yards = yards_of_a_shout(version);
    play.stand(2, 0, yards);
    BOOST_TEST(reached(play, id::shout).size() == (version == Expansion::wotlk ? 4U : 2U));
    play.stand(2, 0, yards + 0.5F);
    BOOST_TEST(!std::ranges::contains(reached(play, id::shout), Guid{2}));
    play.stand(2, 0, yards - 1, 8); // near on the ground, too high
    BOOST_TEST(!std::ranges::contains(reached(play, id::shout), Guid{2}));
    play.stand(2, 0, yards - 1, 4);
    BOOST_TEST(std::ranges::contains(reached(play, id::shout), Guid{2}));
}

// Around whom it is cast on: who casts may be too far of its own spell.
BOOST_DATA_TEST_CASE(around_whom_it_is_cast_on, each_version, version)
{
    Raid play{version};
    play.stand(2, 0, 40);
    play.stand(3, 0, 101);
    BOOST_TEST(reached(play, id::blessing, 2) == (Guids{2, 3}), boost::test_tools::per_element());
    play.stand(3, 0, -61);
    BOOST_TEST(reached(play, id::blessing, 2) == Guids{2}, boost::test_tools::per_element());
    if (version == Expansion::wotlk)
        BOOST_TEST(reached(play, id::heals_them, 2) == Guids{2}, boost::test_tools::per_element()); // 1 is at 40 yards of it
}

BOOST_DATA_TEST_CASE(a_wall_the_dead_the_young_and_the_enemy, each_version, version)
{
    Raid play{version};
    play.world->set_group(3, 21, 0, false);
    play.stand(2, 5);
    play.stand(3, 0, 5);
    auto const reaches = [&](std::uint32_t what, Guid whom) { return std::ranges::contains(reached(play, what, 1), whom); };
    BOOST_TEST(reaches(id::shout, 2));
    play.shared_tables->set_terrain(version, walled(version, 3)); // at 2.5 yards, between 1 and 2
    BOOST_TEST(!reaches(id::shout, 2));
    BOOST_TEST(reaches(id::shout, 3));
    BOOST_TEST(reaches(id::through_walls, 2));
    play.map(3).set(play.entity(3), Field::UNIT_FIELD_HEALTH, 0, {});
    BOOST_TEST((world::life_of(play.map(3), play.entity(3)) != world::Life::alive));
    BOOST_TEST(!reaches(id::shout, 3));
    play.world->set_group(4, 21, 0, false);
    play.stand(4, 0, 6);
    BOOST_TEST(reaches(id::late_gift, 4));
    play.map(4).set(play.entity(4), Field::UNIT_FIELD_LEVEL, 49, {});
    BOOST_TEST(!reaches(id::late_gift, 4));
    BOOST_TEST(reaches(id::gift, 4)); // of the level 1
}

BOOST_AUTO_TEST_CASE(those_it_hurts_the_most)
{
    Raid play{Expansion::wotlk};
    auto const hurt = [&](Guid who, std::uint32_t percent) {
        play.map(who).set(play.entity(who), Field::UNIT_FIELD_HEALTH, play.field(who, Field::UNIT_FIELD_MAXHEALTH) * percent / 100, {});
    };
    hurt(1, 80);
    hurt(3, 30);
    hurt(4, 50);
    BOOST_TEST(reached(play, id::heals_the_worst) == (Guids{3, 4}), boost::test_tools::per_element()); // of the whole raid
    hurt(2, 10);
    BOOST_TEST(reached(play, id::heals_the_worst) == (Guids{2, 3}), boost::test_tools::per_element());
    BOOST_TEST(reached(play, id::of_an_unknown_number).empty());
}

// --- Cast by its player ---

// What a cast of the first one does: those it hits, in the order of the packet. The effects on the others come at the next turn.
struct Done
{
    Guids hits;
    std::vector<std::pair<Guid, client::Miss>> misses;
    int refused = -1;
};
Done cast(Raid& play, std::uint32_t what, Guid on = 0)
{
    play.told.clear();
    play.cast(1, what, on);
    Done out{.hits = {}, .misses = {}, .refused = play.names(1) == "SMSG_CAST_RESULT" ? play.refused(1) : -1};
    auto const all = play.heard(5, Opcode::SMSG_SPELL_GO);
    BOOST_TEST(all.size() == (out.refused == -1 ? 1U : 0U)); // one for all of them
    for (auto const& body : all)
    {
        auto const go = client::read_spell_go(body).value();
        for (auto const one : go.hits)
            out.hits.push_back(static_cast<Guid>(one));
        for (auto const& one : go.misses)
            out.misses.emplace_back(static_cast<Guid>(one.target), one.why);
    }
    return out;
}
Guids with_aura(Raid& play, std::uint32_t what)
{
    Guids out;
    for (Guid const who : {1U, 2U, 3U, 4U, 5U})
        if (world::has_aura(play.map(who), play.entity(who), what))
            out.push_back(who);
    return out;
}

BOOST_DATA_TEST_CASE(the_five_spells_on_a_raid, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Guids const all{1, 2, 3, 4};
    for (auto const what : {id::prayer, id::gift})
    {
        Raid play{version};
        auto const mana = play.field(1, Field::UNIT_FIELD_POWER1);
        // On the last of the second party. Whom it is cast on comes first, where the spell names one that matters.
        BOOST_TEST(cast(play, what, 4).hits == (wotlk ? all : Guids{4, 3}), boost::test_tools::per_element());
        BOOST_TEST(with_aura(play, what) == (wotlk ? Guids{1} : Guids{}), boost::test_tools::per_element()); // on oneself at once
        play.turn();
        BOOST_TEST(with_aura(play, what) == (wotlk ? all : Guids{3, 4}), boost::test_tools::per_element());
        BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == mana - 60); // once
    }
    {
        Raid play{version};
        BOOST_TEST(cast(play, id::shout).hits == (wotlk ? all : Guids{1, 2}), boost::test_tools::per_element());
        play.turn();
        BOOST_TEST(with_aura(play, id::shout) == (wotlk ? all : Guids{1, 2}), boost::test_tools::per_element());
    }
    {
        Raid play{version};
        BOOST_TEST(cast(play, id::blessing, 3).hits == (Guids{3, 2}), boost::test_tools::per_element());
        play.turn();
        BOOST_TEST(with_aura(play, id::blessing) == (Guids{2, 3}), boost::test_tools::per_element());
        BOOST_TEST(cast(play, id::blessing, 5).refused == play.number(spells::CastResult::bad_targets)); // a warrior, not of the raid
    }
    {
        Raid play{version};
        for (Guid const who : all)
            play.map(who).set(play.entity(who), Field::UNIT_FIELD_HEALTH, 10, {});
        auto const its = cast(play, id::heals_them, wotlk ? 2 : 0);
        BOOST_TEST(its.hits == (wotlk ? Guids{2, 1} : Guids{1, 2}), boost::test_tools::per_element());
        BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 60U);
        BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 10U);
        auto const said = play.names(5);
        BOOST_TEST(said.find("SMSG_SPELLHEALLOG") < said.find("SMSG_SPELL_GO"));
        play.turn();
        BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 60U);
        BOOST_TEST(play.field(3, Field::UNIT_FIELD_HEALTH) == 10U);
        BOOST_TEST(play.heard(5, Opcode::SMSG_SPELLHEALLOG).size() == 2U);
    }
}

BOOST_DATA_TEST_CASE(alone_one_has_it_oneself, each_version, version)
{
    Raid play{version};
    play.world->set_group(1, 0, 0, false);
    for (auto const what : {id::prayer, id::gift, id::shout, id::heals_them, id::blessing})
    {
        bool const names = what != id::shout && !(what == id::heals_them && version != Expansion::wotlk);
        BOOST_TEST(cast(play, what, names ? 1 : 0).hits == Guids{1}, boost::test_tools::per_element());
        if (what != id::heals_them)
            BOOST_TEST(with_aura(play, what) == Guids{1}, boost::test_tools::per_element());
        play.turn();
    }
}

// Of no group: any friend may be named, by the client's own rule, and has it alone; it is of its own party that others have it.
BOOST_DATA_TEST_CASE(on_who_is_not_of_the_group, each_version, version)
{
    Raid play{version};
    auto const what = version == Expansion::wotlk ? id::heals_them : id::prayer;
    BOOST_TEST(cast(play, what, 5).hits == Guids{5}, boost::test_tools::per_element());
    play.world->set_group(5, 30, 0, true);
    play.world->set_group(2, 30, 0, false);
    play.turn();
    BOOST_TEST(cast(play, what, 5).hits == (Guids{5, 2}), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(one_of_them_too_far_when_it_leaves, each_version, version)
{
    Raid play{version};
    play.stand(2, 0, yards_of_a_shout(version) + 0.5F);
    BOOST_TEST(!std::ranges::contains(cast(play, id::shout).hits, Guid{2}));
    play.stand(2, 0, yards_of_a_shout(version));
    play.turn();
    BOOST_TEST(std::ranges::contains(cast(play, id::shout).hits, Guid{2}));
    play.stand(2, 0, 90); // too late: it is on its way
    play.turn();
    BOOST_TEST(std::ranges::contains(with_aura(play, id::shout), Guid{2}));
}

// One that an immunity keeps away is told as missed; the others have it.
BOOST_DATA_TEST_CASE(one_of_them_is_immune, each_version, version)
{
    Raid play{version};
    world::put_by_itself(play.map(2), play.entity(2), id::no_magic);
    auto const its = cast(play, id::shout);
    BOOST_TEST(!std::ranges::contains(its.hits, Guid{2}));
    BOOST_TEST(std::ranges::contains(its.hits, Guid{1}));
    BOOST_TEST_REQUIRE(its.misses.size() == 1U);
    BOOST_TEST(its.misses[0].first == 2U);
    BOOST_TEST((its.misses[0].second == client::Miss::immune));
    play.turn();
    BOOST_TEST(!std::ranges::contains(with_aura(play, id::shout), Guid{2}));
}

// Two of the same party in a duel do not help each other meanwhile.
BOOST_DATA_TEST_CASE(one_of_them_is_its_enemy, each_version, version)
{
    Raid play{version};
    play.cast(1, id::duel, 2);
    play.turn();
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    BOOST_TEST_REQUIRE(world::may_strike(play.map(1), play.entity(1), play.entity(2)));
    BOOST_TEST(cast(play, id::shout).hits == (version == Expansion::wotlk ? Guids{1, 3, 4} : Guids{1}), boost::test_tools::per_element());
}

// When no row says how many it takes, it is not cast; nor by halves.
BOOST_DATA_TEST_CASE(an_unknown_number, each_version, version)
{
    Raid play{version};
    BOOST_TEST(cast(play, id::of_an_unknown_number).refused == play.number(spells::CastResult::spell_unavailable));
    for (Guid const who : {1U, 2U, 3U})
        play.map(who).set(play.entity(who), Field::UNIT_FIELD_HEALTH, 10 * who, {});
    BOOST_TEST(cast(play, id::heals_the_worst).hits == (Guids{1, 2}), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_SUITE_END()
