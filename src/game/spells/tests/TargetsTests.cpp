// SPDX-License-Identifier: MIT
#include "game/spells/Targets.h"
#include "game/spells/Attributes.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::spells::test::made;

BOOST_AUTO_TEST_SUITE(targets)

BOOST_AUTO_TEST_CASE(whom_it_needs)
{
    auto const fireball = made([](auto& s) { s.effect = {2, 6, 0}; s.implicit_target_a = {6, 6, 0}; });
    BOOST_TEST((target_needed(fireball) == TargetRule{Where::target, Side::enemy}));
    auto const stance = made([](auto& s) { s.effect = {6, 0, 0}; s.implicit_target_a = {1, 6, 0}; }); // an effect that is not
    BOOST_TEST((target_needed(stance) == TargetRule{}));
    // One effect on anyone, another on a friend: a friend.
    auto const mixed = made([](auto& s) { s.effect = {3, 10, 0}; s.implicit_target_a = {25, 21, 0}; });
    BOOST_TEST((target_needed(mixed) == TargetRule{Where::target, Side::friendly}));
    auto const mend = made([](auto& s) { s.effect = {6, 0, 0}; s.implicit_target_a = {5, 0, 0}; });
    BOOST_TEST((target_needed(mend) == TargetRule{Where::pet, Side::friendly}));
}

BOOST_AUTO_TEST_CASE(who_has_each_effect)
{
    auto const fireball = made([](auto& s) { s.effect = {2, 6, 0}; s.implicit_target_a = {6, 6, 0}; });
    BOOST_TEST((reach_of(fireball, true) == Reach{.target = 3}));
    auto const drain = made([](auto& s) { s.effect = {6, 6, 6}; s.implicit_target_a = {6, 1, 22}; s.implicit_target_b = {0, 0, 15}; });
    BOOST_TEST((reach_of(drain, true) == Reach{.caster = 2, .target = 1, .enemies = 4}));
    auto const heal = made([](auto& s) { s.effect = {10, 0, 0}; s.implicit_target_a = {21, 0, 0}; });
    BOOST_TEST((reach_of(heal, false) == Reach{.caster = 1}));
    auto const lightning = made([](auto& s) { s.effect = {2, 0, 0}; s.implicit_target_a = {6, 0, 0}; s.effect_chain_targets = {3, 0, 0}; });
    BOOST_TEST((reach_of(lightning, true) == Reach{.target = 1, .jumps = 1}));
    auto const wave = made([](auto& s) { s.effect = {10, 0, 0}; s.implicit_target_a = {45, 0, 0}; });
    BOOST_TEST((reach_of(wave, true) == Reach{.target = 1})); // Healing Wave
    auto const chain = made([](auto& s) { s.effect = {10, 0, 0}; s.implicit_target_a = {45, 0, 0}; s.effect_chain_targets = {3, 0, 0}; });
    BOOST_TEST((reach_of(chain, true) == Reach{.target = 1, .jumps = 1}));
    auto const strange = made([](auto& s) { s.effect = {2, 0, 0}; s.implicit_target_a = {110, 0, 0}; });
    BOOST_TEST((reach_of(strange, true) == Reach{.unknown = 1}));
    auto const silent = made([](auto& s) { s.effect = {3, 0, 0}; });
    BOOST_TEST((reach_of(silent, true) == Reach{.target = 1}));
    BOOST_TEST((reach_of(silent, false) == Reach{.caster = 1}));
}

BOOST_AUTO_TEST_CASE(the_right_side)
{
    auto const on = [](std::uint8_t implicit) { return made([&](auto& s) { s.effect = {6, 0, 0}; s.implicit_target_a = {implicit, 0, 0}; }); };
    Aimed foe{.attackable = true};
    Aimed friendly{.helpable = true};
    Aimed companion{.helpable = true, .in_party = true, .in_raid = true};
    BOOST_TEST((side_refusal(on(6), nullptr) == CastResult::bad_implicit_targets));
    BOOST_TEST((side_refusal(on(1), nullptr) == CastResult::none));
    BOOST_TEST((side_refusal(on(6), &foe) == CastResult::none));
    BOOST_TEST((side_refusal(on(6), &friendly) == CastResult::bad_targets));
    BOOST_TEST((side_refusal(on(21), &foe) == CastResult::bad_targets));
    BOOST_TEST((side_refusal(on(25), &foe) == CastResult::none));
    BOOST_TEST((side_refusal(on(35), &friendly) == CastResult::bad_targets));
    BOOST_TEST((side_refusal(on(35), &companion) == CastResult::none));
    BOOST_TEST((side_refusal(on(57), &companion) == CastResult::none));
    BOOST_TEST((side_refusal(on(57), &friendly) == CastResult::bad_targets));
    foe.alive = false;
    BOOST_TEST((side_refusal(on(6), &foe) == CastResult::targets_dead));
    auto rebirth = on(25);
    rebirth.attributes_ex_b = attribute_ex_b::dead_target;
    BOOST_TEST((side_refusal(rebirth, &foe) == CastResult::none));
    Aimed itself{.itself = true, .helpable = true, .in_party = true, .in_raid = true};
    auto intervene = on(21);
    BOOST_TEST((side_refusal(intervene, &itself) == CastResult::none));
    intervene.attributes_ex = attribute_ex::not_on_caster;
    BOOST_TEST((side_refusal(intervene, &itself) == CastResult::bad_targets));
}

BOOST_AUTO_TEST_SUITE_END()
