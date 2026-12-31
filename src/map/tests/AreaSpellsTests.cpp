// SPDX-License-Identifier: MIT
// The spells for several enemies at once: around, in front, from one to another; and the healing that jumps. In the three versions.
#include "map/tests/AreaPlay.h"

#include "map/world/Groups.h"
#include "map/world/Happenings.h"

#include <chrono>
#include <iostream>
#include <numbers>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using Guids = Crowd::Guids;

namespace
{

// What each of the damages told was, by whom it was for.
std::map<Guid, std::uint32_t> damages(Crowd& play, std::uint32_t what)
{
    std::map<Guid, std::uint32_t> out;
    for (auto const& body : play.heard(5, Opcode::SMSG_SPELLNONMELEEDAMAGELOG))
        if (auto const one = client::read_spell_damage(body).value(); one.spell == what)
        {
            BOOST_TEST(!out.contains(static_cast<Guid>(one.target))); // once each
            out[static_cast<Guid>(one.target)] = one.damage;
        }
    return out;
}
using Damages = std::map<Guid, std::uint32_t>;

} // namespace

BOOST_AUTO_TEST_SUITE(area_spells)

BOOST_DATA_TEST_CASE(around_who_casts, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::nova);
    BOOST_TEST(play.hits(id::nova) == (Guids{2, 3, 4}), boost::test_tools::per_element()); // one for all of them; neither itself nor its friend
    BOOST_TEST(play.heard(5, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).empty()); // the next turn
    BOOST_TEST(world::in_combat(play.map(1), play.entity(4))); // from its departure on
    BOOST_TEST(!world::in_combat(play.map(1), play.entity(5)));
    play.turn();
    BOOST_TEST((damages(play, id::nova) == Damages{{2, 20}, {3, 20}, {4, 20}}));
    BOOST_TEST(play.with_aura(id::nova) == (Guids{2, 3, 4}), boost::test_tools::per_element());
    BOOST_TEST(play.health(3) == 980U);
    BOOST_TEST(play.health(5) == 1000U);
}

BOOST_DATA_TEST_CASE(nobody_around, each_version, version)
{
    Crowd play{version};
    play.foes = {};
    play.cast(1, id::nova);
    BOOST_TEST(play.hits(id::nova).empty()); // it goes all the same
    BOOST_TEST(play.refusal() == -1);
}

// As far as its row says, in three dimensions; two yards more when who casts runs.
BOOST_DATA_TEST_CASE(how_far_around, each_version, version)
{
    Crowd play{version};
    play.stand(2, 10);
    play.stand(3, 10.1F);
    play.stand(4, 8, 0, 8);
    play.cast(1, id::nova);
    BOOST_TEST(play.hits(id::nova) == Guids{2}, boost::test_tools::per_element());
    play.move(1, home_x);
    play.stand(3, 12);
    play.stand(4, 12.1F);
    play.turn();
    play.told.clear();
    play.cast(1, id::nova);
    BOOST_TEST(play.hits(id::nova) == (Guids{2, 3}), boost::test_tools::per_element());
    play.move(1, home_x, client::move_flag::forward | client::move_flag::walk);
    play.turn();
    play.told.clear();
    play.cast(1, id::nova);
    BOOST_TEST(play.hits(id::nova) == Guids{2}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(a_wall_and_the_dead, each_version, version)
{
    Crowd play{version};
    play.stand(3, 0, 5);
    play.stand(4, 0, -5);
    play.map(4).set(play.entity(4), Field::UNIT_FIELD_HEALTH, 0, {});
    play.stand(2, 5);
    play.shared_tables->set_terrain(version, walled(version, 3)); // at 2.5 yards, between 1 and 2
    play.cast(1, id::nova);
    BOOST_TEST(play.hits(id::nova) == Guids{3}, boost::test_tools::per_element());
    play.cast(1, id::nova_through_walls);
    BOOST_TEST(play.hits(id::nova_through_walls) == (Guids{2, 3}), boost::test_tools::per_element());
}

// As many as its row says, the nearest; and one behind a wall takes the place of nobody.
BOOST_DATA_TEST_CASE(no_more_than_two, each_version, version)
{
    Crowd play{version};
    play.stand(2, 5);
    play.stand(3, 0, 6);
    play.stand(4, 0, -4);
    play.cast(1, id::clap);
    BOOST_TEST(play.hits(id::clap) == (Guids{2, 4}), boost::test_tools::per_element());
    play.turn();
    BOOST_TEST(play.with_aura(id::clap) == (Guids{2, 4}), boost::test_tools::per_element()); // the same for all it does
    play.told.clear();
    play.shared_tables->set_terrain(version, walled(version, 3));
    play.cast(1, id::clap);
    BOOST_TEST(play.hits(id::clap) == (Guids{3, 4}), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(in_front, each_version, version)
{
    Crowd play{version};
    play.stand(2, 5, 6);     // at 50 degrees
    play.stand(3, 5, -7);    // at 54
    play.stand(4, -5);       // behind
    play.cast(1, id::cone);
    BOOST_TEST(play.hits(id::cone) == Guids{2}, boost::test_tools::per_element());
    play.turn();
    BOOST_TEST((damages(play, id::cone) == Damages{{2, 20}}));
    BOOST_TEST(play.with_aura(id::cone) == Guids{2}, boost::test_tools::per_element());
    play.told.clear();
    play.face(1, std::numbers::pi_v<float>);
    play.cast(1, id::cone);
    BOOST_TEST(play.hits(id::cone) == Guids{4}, boost::test_tools::per_element());
    play.told.clear();
    BOOST_TEST_REQUIRE(world::shared_of(*play.world).game.set(rules::Rule::cast_cone_angle, 360));
    play.cast(1, id::cone);
    BOOST_TEST(play.hits(id::cone) == (Guids{2, 3, 4}), boost::test_tools::per_element());
}

// One of them is immune: the others are not.
BOOST_DATA_TEST_CASE(each_has_its_own_roll, each_version, version)
{
    Crowd play{version};
    int rolls = 0;
    play.map(1).registry().ctx().get<world::Dice>().roll = [&] { return ++rolls == 1 ? 0.0F : 0.999F; }; // the first roll: 2 is missed
    play.cast(1, id::nova_through_walls);
    auto const go = play.gone(id::nova_through_walls).at(0);
    BOOST_TEST(go.hits.size() == 2U);
    BOOST_TEST_REQUIRE(go.misses.size() == 1U);
    BOOST_TEST(go.misses[0].target == 2U);
    BOOST_TEST((go.head.flags & client::cast_flag::misses) != 0U);
    play.turn();
    BOOST_TEST((damages(play, id::nova_through_walls) == Damages{{3, 20}, {4, 20}}));
}

// In 3.3.5a alone; those it misses are not counted.
BOOST_DATA_TEST_CASE(shared_between_many, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Crowd play{version};
    BOOST_TEST_REQUIRE(world::shared_of(*play.world).game.set(rules::Rule::cast_area_targets, 2));
    play.cast(1, id::nova);
    play.turn();
    auto const each = wotlk ? 13U : 20U; // two thirds of 20
    BOOST_TEST((damages(play, id::nova) == Damages{{2, each}, {3, each}, {4, each}}));
    play.told.clear();
    int rolls = 0;
    play.map(1).registry().ctx().get<world::Dice>().roll = [&] { return ++rolls == 1 ? 0.0F : 0.999F; };
    play.cast(1, id::nova_through_walls);
    play.turn();
    BOOST_TEST((damages(play, id::nova_through_walls) == Damages{{3, 20}, {4, 20}}));
}

// What the talents and the auras listen for: a blow each, all of one cast.
BOOST_DATA_TEST_CASE(each_is_a_blow_of_one_cast, each_version, version)
{
    Crowd play{version};
    std::vector<world::Struck> all;
    std::vector<world::SpellGone> casts;
    auto const blows = world::listen<world::Struck>(play.map(1), [&](world::MapCopy&, world::Struck const& it) { all.push_back(it); });
    auto const gone = world::listen<world::SpellGone>(play.map(1), [&](world::MapCopy&, world::SpellGone const& it) { casts.push_back(it); });
    play.cast(1, id::nova);
    play.turn();
    BOOST_TEST_REQUIRE(all.size() == 3U);
    BOOST_TEST_REQUIRE(casts.size() == 1U);
    BOOST_TEST(casts[0].harmful);
    for (auto const& one : all)
    {
        BOOST_TEST(one.hit.from.sets_off);
        BOOST_TEST(one.hit.from.number == casts[0].from.number);
    }
}

// Whom it is cast on has more of it than those around.
BOOST_DATA_TEST_CASE(around_whom_it_is_cast_on, each_version, version)
{
    Crowd play{version};
    play.stand(2, 20);
    play.stand(3, 24);
    play.stand(4, 14);
    play.cast(1, id::around_it, 2);
    BOOST_TEST(play.hits(id::around_it) == (Guids{2, 3}), boost::test_tools::per_element());
    play.turn();
    BOOST_TEST((damages(play, id::around_it) == Damages{{2, 120}, {3, 20}}));
}

// --- From one to another ---

BOOST_DATA_TEST_CASE(to_the_nearest_of_the_one_before, each_version, version)
{
    Crowd play{version};
    play.stand(2, 20);
    play.stand(3, 29.5F); // nearer to 4 than to 2
    play.stand(4, 24);
    play.cast(1, id::lightning, 2);
    BOOST_TEST(play.hits(id::lightning) == (Guids{2, 4, 3}), boost::test_tools::per_element());
    play.turn();
    BOOST_TEST((damages(play, id::lightning) == Damages{{2, 100}, {4, 50}, {3, 25}}));
    play.told.clear();
    play.stand(3, 34.1F); // 10.1 yards from 4
    play.cast(1, id::lightning, 2);
    BOOST_TEST(play.hits(id::lightning) == (Guids{2, 4}), boost::test_tools::per_element()); // and not back to 2
    play.turn();
    play.told.clear();
    play.stand(4, 10, 0.5F); // on the way of the wall of the next one
    play.stand(2, 1);
    play.stand(3, 1, 8);
    play.shared_tables->set_terrain(version, walled(version, 3));
    play.cast(1, id::lightning, 2);
    BOOST_TEST(play.hits(id::lightning) == (Guids{2, 3}), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(a_cleave_goes_by_who_casts_it, each_version, version)
{
    Crowd play{version};
    play.stand(2, 5);
    play.stand(3, 7);     // the nearest of 2
    play.stand(4, 1, 3);  // that of 1
    play.cast(1, id::cleave, 2);
    BOOST_TEST(play.hits(id::cleave) == (Guids{2, 4}), boost::test_tools::per_element());
    play.turn();
    BOOST_TEST((damages(play, id::cleave) == Damages{{2, 100}, {4, 100}}));
    play.told.clear();
    play.stand(4, -1, 3); // behind
    play.cast(1, id::cleave, 2);
    BOOST_TEST(play.hits(id::cleave) == (Guids{2, 3}), boost::test_tools::per_element());
    play.turn();
    play.told.clear();
    play.stand(3, 14); // near enough of 2, not of 1
    play.cast(1, id::cleave, 2);
    BOOST_TEST(play.hits(id::cleave) == Guids{2}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(a_healing_goes_to_who_lacks_the_most, each_version, version)
{
    Crowd play{version};
    play.foes = {4};
    play.hurt(5, 1500);
    play.hurt(2, 1900);
    play.hurt(3, 1700);
    play.map(3).set(play.entity(3), Field::UNIT_FIELD_MAXHEALTH, 2600, {}); // 900: the most, though 1 has a smaller part of its own
    play.hurt(1, 1200);
    play.hurt(4, 1);
    play.stand(5, 0, 5);
    play.stand(2, 2);
    play.stand(3, 5);
    play.cast(1, id::chain_heal, 5);
    BOOST_TEST(play.hits(id::chain_heal) == (Guids{5, 3, 1}), boost::test_tools::per_element());
    BOOST_TEST(play.health(1) == 1225U);
    play.turn();
    BOOST_TEST(play.health(5) == 1600U);
    BOOST_TEST(play.health(3) == 1750U);
    BOOST_TEST(play.health(4) == 1U);
}

// Rather than to one that lacks nothing.
BOOST_DATA_TEST_CASE(a_healing_stops, each_version, version)
{
    Crowd play{version};
    play.foes = {};
    for (Guid const who : {1U, 2U, 3U, 4U})
        play.hurt(who, 2000);
    play.cast(1, id::chain_heal, 5);
    BOOST_TEST(play.hits(id::chain_heal) == Guids{5}, boost::test_tools::per_element());
    play.told.clear();
    play.stand(5, 0, 5);
    play.stand(2, 11, 5); // 11 yards: only in 3.3.5a
    play.hurt(2, 1000);
    play.cast(1, id::chain_heal, 5);
    BOOST_TEST(play.hits(id::chain_heal) == (version == Expansion::wotlk ? Guids{5, 2} : Guids{5}), boost::test_tools::per_element());
}

// On one of its raid: it stays there.
BOOST_DATA_TEST_CASE(a_healing_in_a_raid, each_version, version)
{
    Crowd play{version};
    play.foes = {};
    play.hurt(1, 2000);
    play.stand(5, 0, 5);
    play.hurt(3, 10);
    play.hurt(4, 500);
    for (Guid const who : {1U, 4U, 5U})
        play.world->set_group(who, 21, who == 4 ? 1 : 0, who == 1);
    play.cast(1, id::chain_heal, 5);
    BOOST_TEST(play.hits(id::chain_heal) == (Guids{5, 4}), boost::test_tools::per_element());
}

// --- One that casts another ---

BOOST_DATA_TEST_CASE(a_whirl_casts_another, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::whirl);
    BOOST_TEST(play.hits(id::whirl) == (Guids{2, 3, 4}), boost::test_tools::per_element());
    BOOST_TEST(play.hits(id::of_a_whirl) == (Guids{2, 3, 4}), boost::test_tools::per_element());
    auto const all = play.heard(5, Opcode::SMSG_SPELL_GO);
    BOOST_TEST_REQUIRE(all.size() == 2U);
    BOOST_TEST(client::read_spell_go(all[0]).value().head.spell == id::of_a_whirl); // as the official servers: the one it casts is told first
    play.turn();
    BOOST_TEST(play.health(2) == 973U);
}

BOOST_DATA_TEST_CASE(what_is_not_done_yet, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::mind, 2);
    BOOST_TEST(play.refusal() == play.number(spells::CastResult::spell_unavailable));
    play.told.clear();
    play.cast(1, id::for_ever);
    BOOST_TEST(play.refusal() == play.number(spells::CastResult::spell_unavailable));
}

// How long it takes in the middle of a crowd: CM_MEASURE.
BOOST_AUTO_TEST_CASE(in_the_middle_of_five_hundred)
{
    if (std::getenv("CM_MEASURE") == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_MEASURE is not set: passed over");
        return;
    }
    Crowd play{Expansion::wotlk};
    for (Guid guid = 10; guid < 505; ++guid)
    {
        play.enter(guid, warrior, {}, 60, home_x + 1 + static_cast<float>(guid % 25) * 0.25F);
        play.stand(guid, 1 + static_cast<float>(guid % 25) * 0.25F, static_cast<float>(guid / 25) * 0.25F - 2.5F);
    }
    play.turn(5);
    for (auto const& [name, all_foes] : {std::pair{"its enemies", true}, std::pair{"nobody's enemies", false}})
    {
        play.foes = {};
        if (all_foes)
            for (Guid guid = 10; guid < 505; ++guid)
                play.foes.push_back(guid);
        for (auto const what : {id::nova, id::nova, id::holy_ground})
        {
            auto const us = [&](auto const& f) {
                auto const from = std::chrono::steady_clock::now();
                f();
                return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count();
            };
            for (Guid guid = 10; guid < 505; ++guid)
                play.hurt(guid, 1000);
            play.turn(3);
            play.told.clear();
            auto const cast = us([&] { play.cast(1, what); });
            double longest = 0;
            double all = 0;
            for (int i = 0; i < 80; ++i)
            {
                play.told.clear();
                auto const one = us([&] { play.turn(); });
                longest = std::max(longest, one);
                all += one;
            }
            std::cout << std::format("500 around, {:<18} {:<12} the cast {:8.0f} us, the turns after: mean {:8.0f}, longest {:8.0f}\n", name, what == id::nova ? "a nova" : "a ground", cast, all / 80, longest);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
