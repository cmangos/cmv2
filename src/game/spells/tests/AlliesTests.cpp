// SPDX-License-Identifier: MIT
#include "game/spells/Allies.h"
#include "game/spells/Attributes.h"
#include "game/spells/Targets.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::spells::test::made;
using Around = AllyRule::Around;
using Of = AllyRule::Of;

namespace
{

cm::gamedata::Spell aimed(std::uint8_t a, std::uint8_t b = 0, std::uint8_t effect = 6)
{
    return made([&](auto& s) { s.effect = {effect, 0, 0}; s.implicit_target_a = {a, 0, 0}; s.implicit_target_b = {b, 0, 0}; });
}

} // namespace

BOOST_AUTO_TEST_SUITE(allies)

BOOST_AUTO_TEST_CASE(for_whom)
{
    BOOST_TEST((ally_rule(aimed(20), 0) == AllyRule{Around::caster, Of::subgroup}));     // Battle Shout, until 2.4.3
    BOOST_TEST((ally_rule(aimed(22, 33), 0) == AllyRule{Around::caster, Of::subgroup})); // Heroism, in 2.4.3
    BOOST_TEST((ally_rule(aimed(56), 0) == AllyRule{Around::caster, Of::raid}));         // Gift of the Wild, in 3.3.5a
    BOOST_TEST((ally_rule(aimed(1, 56), 0) == AllyRule{Around::caster, Of::raid}));      // Horn of Winter
    BOOST_TEST((ally_rule(aimed(37), 0) == AllyRule{Around::target, Of::subgroup}));     // Gift of the Wild, until 2.4.3
    BOOST_TEST((ally_rule(aimed(21, 37), 0) == AllyRule{Around::target, Of::subgroup})); // Prayer of Healing, in 3.3.5a
    BOOST_TEST((ally_rule(aimed(61), 0) == AllyRule{Around::target, Of::class_in_raid}));
    for (auto const alone : {1, 21, 35, 57, 6, 0, 31, 33, 34})
        BOOST_TEST(!ally_rule(aimed(static_cast<std::uint8_t>(alone)), 0), alone);
    BOOST_TEST(!ally_rule(aimed(20), 1)); // it has no such effect
    for (auto const other : {35, 65, 27, 113, 18}) // kept around someone, on the ground, for the dead
        BOOST_TEST(!ally_rule(aimed(20, 0, static_cast<std::uint8_t>(other)), 0), other);
    // How many the row says; else it is not known here.
    auto some = aimed(63, 31, 10);
    BOOST_TEST(!ally_rule(some, 0));
    some.max_targets = 5;
    BOOST_TEST((ally_rule(some, 0) == AllyRule{Around::target, Of::raid, true}));
    some = aimed(22, 30, 10);
    some.max_targets = 3;
    BOOST_TEST((ally_rule(some, 0) == AllyRule{Around::caster, Of::raid, true}));
    auto jumps = aimed(37, 0, 10);
    jumps.effect_chain_targets = {3, 0, 0};
    BOOST_TEST(!ally_rule(jumps, 0));
}

BOOST_AUTO_TEST_CASE(who_has_it_whatever_the_others)
{
    BOOST_TEST((reach_of(aimed(20), false) == Reach{.caster = 1, .allies = 1}));
    BOOST_TEST((reach_of(aimed(37), true) == Reach{.target = 1, .allies = 1}));
    BOOST_TEST((reach_of(aimed(37), false) == Reach{.caster = 1, .allies = 1}));
    BOOST_TEST((reach_of(aimed(20, 0, 35), false) == Reach{.world = 1}));
    BOOST_TEST((reach_of(aimed(37, 0, 35), true) == Reach{.target = 1, .world = 1}));
    BOOST_TEST((target_needed(aimed(20)) == TargetRule{})); // no unit is named
    // On any friend, of the group of who casts or not; a blessing for a class, in its raid alone.
    Aimed const stranger{.helpable = true};
    BOOST_TEST((side_refusal(aimed(37), &stranger) == CastResult::none));
    BOOST_TEST((side_refusal(aimed(21, 37), &stranger) == CastResult::none));
    BOOST_TEST((side_refusal(aimed(61), &stranger) == CastResult::bad_targets));
}

BOOST_AUTO_TEST_CASE(near_enough)
{
    auto const shout = aimed(56);
    AllyRule const raid{Around::caster, Of::raid};
    Ally const centre{.x = 100, .y = 50, .z = 10};
    auto const at = [](float x, float y, float z) { return Ally{.x = 100 + x, .y = 50 + y, .z = 10 + z}; };
    BOOST_TEST(reaches(shout, raid, centre, centre, 30));
    BOOST_TEST(reaches(shout, raid, centre, at(30, 0, 0), 30));
    BOOST_TEST(!reaches(shout, raid, centre, at(30.5F, 0, 0), 30));
    BOOST_TEST(reaches(shout, raid, centre, at(29, 0, 7), 30));
    BOOST_TEST(!reaches(shout, raid, centre, at(29, 0, 8), 30)); // near on the ground, too high
}

BOOST_AUTO_TEST_CASE(of_which_group)
{
    auto const shout = aimed(56);
    Ally const centre{.subgroup = 2, .class_id = 4};
    Ally const other_party{.subgroup = 3, .class_id = 4};
    Ally const other_class{.subgroup = 2, .class_id = 5};
    BOOST_TEST(reaches(shout, {Around::caster, Of::raid}, centre, other_party, 30));
    BOOST_TEST(!reaches(shout, {Around::caster, Of::subgroup}, centre, other_party, 30));
    BOOST_TEST(reaches(shout, {Around::caster, Of::subgroup}, centre, other_class, 30));
    BOOST_TEST(reaches(shout, {Around::target, Of::class_in_raid}, centre, other_party, 30));
    BOOST_TEST(!reaches(shout, {Around::target, Of::class_in_raid}, centre, other_class, 30));
    BOOST_TEST(!reaches(shout, {}, centre, centre, 30));
}

BOOST_AUTO_TEST_CASE(neither_the_dead_nor_who_is_too_young)
{
    auto gift = aimed(56);
    gift.spell_level = 60;
    AllyRule const raid{Around::caster, Of::raid};
    BOOST_TEST(reaches(gift, raid, {}, {.level = 50}, 30));
    BOOST_TEST(!reaches(gift, raid, {}, {.level = 49}, 30));
    BOOST_TEST(!reaches(gift, raid, {}, {.level = 60, .alive = false}, 30));
    gift.effect = {10, 0, 0}; // a healing: whatever its level
    BOOST_TEST(reaches(gift, raid, {}, {.level = 1}, 30));
}

BOOST_AUTO_TEST_CASE(those_who_have_the_least_health_left)
{
    std::vector<Ally> const all{{.health = 1}, {.health = 0.5}, {.health = 0.9}, {.health = 0.5}, {.health = 0.1}};
    using Places = std::vector<std::size_t>;
    BOOST_TEST((most_wounded(all, 3) == Places{1, 3, 4}));
    BOOST_TEST((most_wounded(all, 2) == Places{1, 4})); // as hurt: the first
    BOOST_TEST((most_wounded(all, 9) == Places{0, 1, 2, 3, 4}));
    BOOST_TEST(most_wounded({}, 3).empty());
}

BOOST_AUTO_TEST_SUITE_END()
