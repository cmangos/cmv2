// SPDX-License-Identifier: MIT
#include "game/spells/Enemies.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <numbers>
#include <ostream>

using namespace cm::spells;
using cm::link::Expansion;
using cm::spells::test::made;

namespace
{

auto aimed(std::uint8_t a, std::uint8_t b = 0, std::uint8_t effect = 2)
{
    return made([&](auto& s) {
        s.effect = {effect, 0, 0};
        s.implicit_target_a = {a, 0, 0};
        s.implicit_target_b = {b, 0, 0};
    });
}

} // namespace

BOOST_AUTO_TEST_SUITE(enemies)

BOOST_AUTO_TEST_CASE(around_whom)
{
    auto const is = [](std::uint8_t a, std::uint8_t b, Around around) { return enemies_of(aimed(a, b), 0) == around; };
    BOOST_TEST(is(22, 15, Around::caster)); // Arcane Explosion
    BOOST_TEST(is(15, 0, Around::caster));
    BOOST_TEST(is(18, 16, Around::caster)); // Hellfire
    BOOST_TEST(is(53, 16, Around::target));
    BOOST_TEST(is(87, 16, Around::target));
    BOOST_TEST(is(16, 0, Around::place));    // Flamestrike
    BOOST_TEST(is(76, 16, Around::channel)); // each strike of a blizzard
    BOOST_TEST(is(24, 0, Around::front));    // a cone, before 3.3.5a
    BOOST_TEST(is(104, 0, Around::front));
    BOOST_TEST(is(6, 0, Around::nobody));
    BOOST_TEST(is(22, 0, Around::nobody));
    BOOST_TEST(is(22, 33, Around::nobody)); // friends
    for (auto const effect : std::array<std::uint8_t, 4>{27, 28, 64, 129})
        BOOST_TEST((enemies_of(aimed(22, 15, effect), 0) == Around::nobody));
    auto cleaves = aimed(6);
    cleaves.effect_chain_targets[0] = 2;
    BOOST_TEST((enemies_of(cleaves, 0) == Around::nobody));
}

BOOST_AUTO_TEST_CASE(on_the_ground)
{
    BOOST_TEST((ground_of(aimed(28, 0, 27), 0) == Around::place));
    BOOST_TEST((ground_of(aimed(16, 0, 27), 0) == Around::place));
    BOOST_TEST((ground_of(aimed(18, 16, 27), 0) == Around::caster));
    BOOST_TEST((ground_of(aimed(18, 0, 27), 0) == Around::nobody)); // a horse that comes: it is for nobody
    BOOST_TEST((ground_of(aimed(28), 0) == Around::nobody));
    BOOST_TEST(!ground_names_them(aimed(28, 0, 27), 0));
    BOOST_TEST(ground_names_them(aimed(18, 16, 27), 0));
    BOOST_TEST(aims_at_a_place(aimed(28, 0, 27)));
    BOOST_TEST(aims_at_a_place(aimed(16)));
    BOOST_TEST(!aims_at_a_place(aimed(18, 16, 27)));
}

BOOST_AUTO_TEST_CASE(jumps)
{
    auto lightning = aimed(6);
    lightning.effect_chain_targets[0] = 3;
    lightning.effect_chain_amplitude[0] = 0.7F;
    auto its = jumping_of(lightning, 0);
    BOOST_TEST(its.most == 3);
    BOOST_TEST(its.left == 0.7F);
    BOOST_TEST(!its.heals);
    BOOST_TEST(!its.from_caster);
    BOOST_TEST(!its.in_front);
    lightning.attributes_ex_b = 0x1000; // a cleave
    BOOST_TEST(jumping_of(lightning, 0).from_caster);
    BOOST_TEST(jumping_of(lightning, 0).in_front);
    lightning.attributes_ex_b = 0;
    lightning.attributes_ex_d = 0x40000; // a shield that is thrown
    BOOST_TEST(!jumping_of(lightning, 0).from_caster);
    BOOST_TEST(jumping_of(lightning, 0).in_front);
    auto heal = aimed(45, 0, 10);
    BOOST_TEST(!jumping_of(heal, 0)); // Healing Wave
    heal.effect_chain_targets[0] = 3;
    BOOST_TEST(jumping_of(heal, 0).heals);
    BOOST_TEST(jump_distance(Expansion::classic, true, 10) == 10);
    BOOST_TEST(jump_distance(Expansion::tbc, true, 10) == 10);
    BOOST_TEST(jump_distance(Expansion::wotlk, true, 10) == 12.5F);
    BOOST_TEST(jump_distance(Expansion::wotlk, false, 10) == 10);
}

BOOST_AUTO_TEST_CASE(shared_by_many)
{
    BOOST_TEST(part_for_each(Expansion::wotlk, 10, 10) == 1);
    BOOST_TEST(part_for_each(Expansion::wotlk, 20, 10) == 0.5);
    BOOST_TEST(part_for_each(Expansion::wotlk, 20, 0) == 1);
    BOOST_TEST(part_for_each(Expansion::tbc, 20, 10) == 1);
    BOOST_TEST(part_for_each(Expansion::classic, 20, 10) == 1);
}

BOOST_AUTO_TEST_CASE(in_front)
{
    constexpr float north = std::numbers::pi_v<float> / 2;
    BOOST_TEST(within_angle(0, 5, 0, 104));
    BOOST_TEST(within_angle(0, 5, 6, 104)); // at 50 degrees
    BOOST_TEST(!within_angle(0, 5, 7, 104)); // at 54
    BOOST_TEST(!within_angle(0, 5, -7, 104));
    BOOST_TEST(within_angle(north, 0, 5, 104));
    BOOST_TEST(!within_angle(north, 5, 0, 104));
    BOOST_TEST(within_angle(0, 0, 5, 180));
    BOOST_TEST(!within_angle(0, -0.1F, 5, 180));
    BOOST_TEST(within_angle(0, -5, 0, 360));
    BOOST_TEST(within_angle(0, 0, 0, 104)); // at the same place
}

BOOST_AUTO_TEST_SUITE_END()
