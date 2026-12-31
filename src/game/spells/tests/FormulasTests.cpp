// SPDX-License-Identifier: MIT
// The numbers of a spell. Those with a haste, a level or combo points are the official servers': 2.3.0 to 3.2.2a.
#include "game/spells/Formulas.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::gamedata::Spell;
using cm::link::Expansion;
using cm::spells::test::made;
using cm::spells::test::some_data;

BOOST_AUTO_TEST_SUITE(formulas)

BOOST_AUTO_TEST_CASE(the_time_of_a_cast)
{
    auto const data = some_data();
    auto spell = made([](auto& s) { s.casting_time_index = 22; });
    Caster caster;
    BOOST_TEST(cast_time(data, spell, caster) == 2500U);
    caster.cast_speed = 1 / 1.3F;
    BOOST_TEST(cast_time(data, spell, caster) == 1923U); // 1,923.08
    caster.cast_speed = 0.989335F;
    BOOST_TEST(cast_time(data, spell, caster) == 2473U); // 2,473.3
    caster.cast_speed = 0.8703F;
    spell.casting_time_index = 14;
    BOOST_TEST(cast_time(data, spell, caster) == 2611U); // 2,610.9: to the nearest, not below
    // Neither an ability, nor a trade, nor what no modifier touches.
    for (auto const bit : {attribute::ability, attribute::trade_skill})
    {
        auto other = spell;
        other.attributes = bit;
        BOOST_TEST(cast_time(data, other, caster) == 3000U);
    }
    spell.attributes_ex_c = attribute_ex_c::no_modifiers;
    BOOST_TEST(cast_time(data, spell, caster) == 3000U);
    spell.casting_time_index = 1;
    BOOST_TEST(cast_time(data, spell, caster) == 0U);
    spell.casting_time_index = 4242;
    BOOST_TEST(cast_time(data, spell, caster) == 0U);
}

// Half a second to aim, and the haste of the weapon over both.
BOOST_AUTO_TEST_CASE(the_time_of_a_shot)
{
    auto const data = some_data();
    auto shot = made([](auto& s) { s.attributes = attribute::ranged_slot | attribute::ability; });
    Caster hunter;
    hunter.cast_speed = 0.5F; // of no use here
    shot.casting_time_index = 1;
    BOOST_TEST(cast_time(data, shot, hunter) == 500U);
    hunter.ranged_speed = 1 / 1.15F;
    BOOST_TEST(cast_time(data, shot, hunter) == 435U);
    shot.casting_time_index = 22;
    BOOST_TEST(cast_time(data, shot, hunter) == 2609U); // Aimed Shot, with a quiver
    shot.casting_time_index = 100;
    BOOST_TEST(cast_time(data, shot, hunter) == 0U); // Arcane Shot: at once
    shot.attributes_ex_c = attribute_ex_c::no_modifiers;
    shot.casting_time_index = 1;
    BOOST_TEST(cast_time(data, shot, hunter) == 435U);
}

BOOST_AUTO_TEST_CASE(a_trade_gets_quicker_with_the_skill)
{
    auto const data = some_data();
    auto const powder = made([](auto& s) { s.casting_time_index = 33; s.base_level = 1; s.attributes = attribute::trade_skill; });
    auto const with_skill = [&](std::uint32_t skill) {
        Caster caster;
        caster.level = spell_level(powder, 70, skill);
        return cast_time(data, powder, caster);
    };
    BOOST_TEST(with_skill(5) == 5125U);
    BOOST_TEST(with_skill(35) == 4375U);
    BOOST_TEST(with_skill(300) == 3000U);
    BOOST_TEST(with_skill(375) == 3000U);
}

BOOST_AUTO_TEST_CASE(the_level_of_a_spell)
{
    auto spell = made([](auto& s) { s.max_level = 40; });
    BOOST_TEST(spell_level(spell, 30) == 30U);
    BOOST_TEST(spell_level(spell, 70) == 40U);
    BOOST_TEST(spell_level(spell, 70, 0) == 0U);
    BOOST_TEST(spell_level(spell, 70, 350) == 40U);
    BOOST_TEST(spell_level(spell, 70, 124) == 24U);
    spell.max_level = 0;
    BOOST_TEST(spell_level(spell, 80) == 80U);

    auto const data = some_data();
    BOOST_TEST(skill_of(data, 133, 1, 8).value() == 8U); // a mage's
    BOOST_TEST(!skill_of(data, 133, 1, 1).has_value());
    BOOST_TEST(skill_of(data, 2575, 5, 1).value() == 186U); // anyone's
    BOOST_TEST(skill_of(data, 20549, 6, 11).value() == 754U); // a tauren's
    BOOST_TEST(!skill_of(data, 20549, 1, 11).has_value());
    BOOST_TEST(!skill_of(data, 5, 1, 1).has_value());
}

BOOST_AUTO_TEST_CASE(how_long_it_lasts)
{
    auto const data = some_data();
    auto spell = made([](auto& s) { s.duration_index = 9; });
    Caster caster;
    caster.cast_speed = 0.8F;
    BOOST_TEST(duration(data, spell, caster).value() == 30000U);
    spell.attributes_ex_e = attribute_ex_e::hasted_duration;
    BOOST_TEST(duration(data, spell, caster).value() == 24000U);
    auto ritual = spell; // its portal does not come sooner
    ritual.effect = {50, 0, 0};
    BOOST_TEST(duration(data, ritual, caster).value() == 30000U);
    spell.attributes_ex_c = attribute_ex_c::no_modifiers;
    BOOST_TEST(duration(data, spell, caster).value() == 30000U);
    spell.duration_index = 21;
    BOOST_TEST(!duration(data, spell, caster).has_value());
    // Without a row: a passive aura stays, anything else has no duration to give.
    spell.duration_index = 0;
    BOOST_TEST(duration(data, spell, caster).value() == 0U);
    spell.attributes = attribute::passive;
    BOOST_TEST(!duration(data, spell, caster).has_value());
}

BOOST_AUTO_TEST_CASE(combo_points_make_it_longer)
{
    auto const data = some_data();
    auto slice = made([](auto& s) { s.duration_index = 165; s.attributes_ex = attribute_ex::finishing_duration; });
    Caster rogue;
    for (auto const& [points, ms] : {std::pair{0, 6000U}, {1, 9000U}, {2, 12000U}, {3, 15000U}, {4, 18000U}, {5, 21000U}, {9, 21000U}})
    {
        rogue.combo_points = static_cast<std::uint8_t>(points);
        BOOST_TEST(duration(data, slice, rogue).value() == ms);
    }
    slice.attributes_ex = 0;
    BOOST_TEST(duration(data, slice, rogue).value() == 6000U);
}

// The resurrection sickness: from level 11 a minute, one more at each, ten at most.
BOOST_AUTO_TEST_CASE(levels_make_it_longer)
{
    auto const data = some_data();
    auto const sickness = made([](auto& s) { s.duration_index = 427; });
    for (auto const& [level, ms] : {std::pair{1U, 0U}, {10U, 0U}, {11U, 60000U}, {15U, 300000U}, {19U, 540000U}, {20U, 600000U}, {80U, 600000U}})
    {
        Caster caster;
        caster.level = level;
        BOOST_TEST(duration(data, sickness, caster).value() == ms);
    }
}

BOOST_AUTO_TEST_CASE(when_it_can_be_cast_again)
{
    auto data = some_data();
    auto spell = made([](auto& s) {
        s.recovery_time = 8000;
        s.category = 47;
        s.category_recovery_time = 1000;
        s.start_recovery_category = 133;
        s.start_recovery_time = 1500;
    });
    Caster caster;
    BOOST_TEST((recovery(data, spell, caster) == Recovery{8000, 47, 1000, 133, 1500, false, false}));
    // Haste, on the global one alone, down to a second.
    caster.cast_speed = 0.8F;
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1200U);
    BOOST_TEST(recovery(data, spell, caster).spell_ms == 8000U);
    caster.cast_speed = 0.5F;
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1000U);
    caster.cast_speed = 1.5F;
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1500U);
    caster.cast_speed = 0.8F;
    data.version = Expansion::classic;
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1500U);
    data.version = Expansion::tbc;
    spell.attributes = attribute::ability;
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1500U);
    spell.attributes = 0;
    spell.defense_type = 2;
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1500U);
    spell.defense_type = 1;
    spell.start_recovery_time = 1000; // a rogue's
    BOOST_TEST(recovery(data, spell, caster).global_ms == 1000U);

    spell.attributes = attribute::recovery_on_event;
    BOOST_TEST(recovery(data, spell, caster).on_event);
    BOOST_TEST((recovery(data, spell, caster, {4, 60000, 30000}).spell_ms == 60000U));
    BOOST_TEST((recovery(data, spell, caster, {4, 60000, 30000}).category == 4U));
    BOOST_TEST((recovery(data, spell, caster, {0, -1, -1}).category_ms == 1000U));
    spell.category = 170;
    caster.ranged_weapon_ms = 2800;
    BOOST_TEST(recovery(data, spell, caster).category_ms == 2800U);
    spell.category = 351;
    BOOST_TEST(recovery(data, spell, caster).every_spell);
    spell.category = 0;
    BOOST_TEST(recovery(data, spell, caster).category_ms == 0U);
}

BOOST_AUTO_TEST_CASE(a_shot_waits_for_the_next)
{
    auto const data = some_data();
    auto shot = made([](auto& s) { s.attributes = attribute::ranged_slot; });
    Caster hunter;
    hunter.ranged_attack_ms = 2434;
    BOOST_TEST(recovery(data, shot, hunter).spell_ms == 2434U);
    shot.attributes_ex_b = attribute_ex_b::keeps_attack_timers;
    BOOST_TEST(recovery(data, shot, hunter).spell_ms == 0U);
}

BOOST_AUTO_TEST_CASE(talents_change_them)
{
    auto const data = some_data();
    auto const spell = made([](auto& s) {
        s.spell_class_set = 3;
        s.spell_class_mask = {1, 0, 0};
        s.casting_time_index = 14;
        s.duration_index = 9;
        s.recovery_time = 8000;
        s.category = 47;
        s.category_recovery_time = 8000;
        s.start_recovery_time = 1500;
        s.start_recovery_category = 133;
        s.mana_cost = 100;
        s.range_index = 4;
        s.effect_radius_index = {14, 0, 0};
        s.effect_base_points = {99, 0, 0};
        s.effect_die_sides = {1, 0, 0};
        s.effect_aura_period = {3000, 0, 0};
        s.effect_chain_targets = {3, 0, 0};
    });
    Modifiers talents{data.version, 3};
    auto const add = [&](Op op, bool percent, std::int32_t amount) { talents.add(op, percent, {1, 0, 0}, amount); };
    add(Op::cast_time, false, -500);
    add(Op::duration, true, 20);
    add(Op::recovery, false, -2000);
    add(Op::global_recovery, false, -100);
    add(Op::cost, true, -10);
    add(Op::range, true, 20);
    add(Op::radius, true, 25);
    add(Op::every_effect, true, 10);
    add(Op::effect_1, false, 5);
    add(Op::period, false, -1000);
    add(Op::jumps, false, 1);
    Caster mage;
    mage.cast_speed = 0.9F;
    mage.modifiers = &talents;
    BOOST_TEST(cast_time(data, spell, mage) == 2250U); // the talent, then the haste
    BOOST_TEST(duration(data, spell, mage).value() == 36000U);
    auto again = recovery(data, spell, mage);
    BOOST_TEST(again.spell_ms == 6000U);
    BOOST_TEST(again.category_ms == 6000U);
    BOOST_TEST(again.global_ms == 1250U); // the haste, then the talent
    auto fixed = spell;
    fixed.attributes_ex_f = attribute_ex_f::category_not_modified;
    BOOST_TEST(recovery(data, fixed, mage).category_ms == 8000U);
    BOOST_TEST(cost(data, spell, mage, {}).amount == 90U);
    BOOST_TEST(range(data, spell, mage, {}).most == 36);
    BOOST_TEST(radius(data, spell, 0, mage) == 10);
    BOOST_TEST(amount(spell, 0, mage).least == 115); // 100 and a tenth, then 5
    BOOST_TEST(period(spell, 0, mage) == 2000U);
    BOOST_TEST(chain_targets(spell, 0, mage) == 4U);
}

BOOST_AUTO_TEST_CASE(what_it_costs)
{
    auto const data = some_data();
    Caster caster;
    Powers powers;
    powers.base_mana = 2241;
    powers.base_health = 1000;
    powers.health = 640;
    powers.now = {5000, 300, 0, 80, 0, 0, 0};
    auto spell = made([](auto& s) { s.mana_cost_pct = 9; });
    BOOST_TEST((cost(data, spell, caster, powers) == Cost{0, 201, {}, 0})); // 201.69: what is over is left
    spell.mana_cost = 50;
    BOOST_TEST(cost(data, spell, caster, powers).amount == 251U);
    spell.mana_cost_per_level = 2;
    spell.base_level = 10;
    caster.level = 20;
    BOOST_TEST(cost(data, spell, caster, powers).amount == 271U);
    powers.cost_added[2] = 7;
    powers.cost_multiplied[2] = -0.5F;
    BOOST_TEST(cost(data, spell, caster, powers).amount == 271U); // of fire, not of this school
    spell.school_mask = 4;
    BOOST_TEST(cost(data, spell, caster, powers).amount == 139U);
    spell.school_mask = 0;
    spell.school = 2; // 1.12.1's number of the same
    BOOST_TEST(cost(data, spell, caster, powers).amount == 139U);
    powers.cost_added[2] = -5000;
    BOOST_TEST(cost(data, spell, caster, powers).amount == 0U);

    auto const tap = made([](auto& s) { s.power_type = power::health; s.mana_cost_pct = 20; });
    BOOST_TEST((cost(data, tap, caster, powers) == Cost{power::health, 200, {}, 0}));
    auto const hands = made([](auto& s) { s.attributes_ex = attribute_ex::all_power; });
    BOOST_TEST(cost(data, hands, caster, powers).amount == 5000U);
    auto const roar = made([](auto& s) { s.power_type = power::energy; s.mana_cost_pct = 25; });
    BOOST_TEST(cost(data, roar, caster, powers).amount == 25U);
    auto const shiv = made([](auto& s) { s.power_type = power::energy; s.mana_cost = 20; s.attributes_ex_d = attribute_ex_d::weapon_speed_cost; });
    powers.weapon_ms = 1800;
    BOOST_TEST(cost(data, shiv, caster, powers).amount == 38U);
}

BOOST_AUTO_TEST_CASE(runes)
{
    auto const data = some_data();
    auto const strike = made([](auto& s) { s.power_type = power::rune; s.rune_cost = 7; s.spell_class_set = 15; s.spell_class_mask = {1, 0, 0}; });
    Caster knight;
    auto const price = cost(data, strike, knight, {});
    BOOST_TEST((price == Cost{power::rune, 0, {0, 1, 1}, 150}));
    Modifiers free{Expansion::wotlk, 15};
    free.add(Op::cost, true, {1, 0, 0}, -100);
    knight.modifiers = &free;
    BOOST_TEST((cost(data, strike, knight, {}).runes == std::array<std::uint8_t, 3>{}));


    Runes hand{{{Rune::blood}, {Rune::blood}, {Rune::unholy}, {Rune::unholy}, {Rune::frost}, {Rune::frost}}};
    BOOST_TEST(int{choose_runes(hand, {0, 1, 1}).value()} == 0b010100);
    hand[2].ready = false;
    BOOST_TEST(int{choose_runes(hand, {0, 1, 1}).value()} == 0b011000);
    hand[3].ready = false;
    BOOST_TEST(!choose_runes(hand, {0, 1, 1}).has_value());
    // Death runes stand for what lacks; the one in the place of an unholy rune before the others.
    hand[0].kind = Rune::death;
    BOOST_TEST(int{choose_runes(hand, {0, 1, 1}).value()} == 0b010001);
    hand[3] = {Rune::death, true};
    BOOST_TEST(int{choose_runes(hand, {0, 1, 1}).value()} == 0b011000);
    BOOST_TEST(int{choose_runes(hand, {0, 2, 0}).value()} == 0b001001);
    BOOST_TEST(!choose_runes(hand, {0, 3, 0}).has_value());
    BOOST_TEST(int{choose_runes(hand, {0, 0, 0}).value()} == 0);
}

BOOST_AUTO_TEST_CASE(how_far)
{
    auto const data = some_data();
    Caster caster;
    Aim aim;
    aim.target_reach = 1.5F;
    auto spell = made([](auto& s) { s.range_index = 4; });
    BOOST_TEST(range(data, spell, caster, aim).most == 33); // from skin to skin
    BOOST_TEST(range(data, spell, caster, {}).most == 30);  // a place
    aim.both_run = true;
    BOOST_TEST(range(data, spell, caster, aim).most == 33);
    aim.target_is_player = true;
    BOOST_TEST(range(data, spell, caster, aim).most == 33 + 8.0F / 3);
    aim.both_run = false;
    spell.range_index = 34;
    BOOST_TEST(range(data, spell, caster, aim).least == 11);
    BOOST_TEST(range(data, spell, caster, aim).most == 28);
    spell.range_index = 162;
    BOOST_TEST(range(data, spell, caster, aim).most == 23);
    aim.friendly = true;
    BOOST_TEST(range(data, spell, caster, aim).most == 33);

    spell.range_index = 2;
    BOOST_TEST(range(data, spell, caster, aim).most == 5); // 4.33 of arms: 5 at least
    aim.target_reach = 4.0F;
    BOOST_TEST(range(data, spell, caster, aim).most == 5.5F + 4.0F / 3);
    BOOST_TEST(range_leeway(data, spell, range(data, spell, caster, aim)) == 0);

    spell.range_index = 114;
    spell.attributes = attribute::ranged_slot;
    aim.target_reach = 1.5F;
    aim.ranged_weapon = 100;
    BOOST_TEST(range(data, spell, caster, aim).least == 5);
    BOOST_TEST(range(data, spell, caster, aim).most == 38);
    BOOST_TEST(range_leeway(data, spell, {0, 38}) == 3);
    BOOST_TEST(range_leeway(data, spell, {0, 20}) == 2);
    spell.attributes = attribute::next_swing;
    BOOST_TEST(range(data, spell, caster, aim).most == 100);
    BOOST_TEST(radius(data, made([](auto& s) { s.effect_radius_index = {0, 99, 0}; }), 1, {.level = 10}) == 10);
    BOOST_TEST(radius(data, made([](auto& s) { s.effect_radius_index = {0, 99, 0}; }), 1, {.level = 80}) == 20);
    BOOST_TEST(radius(data, spell, 0, caster) == 0);
}

BOOST_AUTO_TEST_CASE(how_much)
{
    Caster caster;
    caster.level = 5;
    auto spell = made([](auto& s) {
        s.base_level = 1;
        s.effect_base_points = {13, -11, 499};
        s.effect_die_sides = {9, 1, 0};
        s.effect_real_points_per_level = {0.6F, 0, 0};
    });
    auto const fire = amount(spell, 0, caster); // 14 to 22, and 2.4
    BOOST_TEST(fire.least == 16.4, boost::test_tools::tolerance(1e-6));
    BOOST_TEST(fire.most == 24.4, boost::test_tools::tolerance(1e-6));
    BOOST_TEST(fire.at(0) == 16);
    BOOST_TEST(fire.at(0.999F) == 24);
    BOOST_TEST(fire.at(0.5F) == 20);
    BOOST_TEST(amount(spell, 1, caster).at(0.7F) == -10);
    BOOST_TEST(amount(spell, 2, caster).at(0.3F) == 499); // no die: nothing is thrown
    caster.level = 1;
    BOOST_TEST(amount(spell, 0, caster).least == 14);
    caster.level = 0; // no skill for it: no less than at its own level
    BOOST_TEST(amount(spell, 0, caster).least == 14);
    spell.effect_points_per_combo = {100, 0, 0};
    caster.combo_points = 5;
    BOOST_TEST(amount(spell, 0, caster).least == 514);
    // As many of each face.
    std::array<int, 9> faces{};
    spell.effect_points_per_combo = {};
    for (int i = 0; i < 9000; ++i)
        ++faces.at(static_cast<std::size_t>(amount(spell, 0, caster).at(static_cast<float>(i) / 9000) - 14));
    for (auto const face : faces)
        BOOST_TEST(std::abs(face - 1000) <= 1);
}

// A bolt that slows and hurts, and the talent that makes it slow more: its operation is another in 1.12.1, where it goes by the aura.
BOOST_AUTO_TEST_CASE(what_changes_one_effect)
{
    auto const bolt = made([](auto& s) {
        s.spell_class_set = 3;
        s.spell_class_mask = {0x20, 0, 0};
        s.effect = {6, 2, 6};
        s.effect_aura = {33, 0, 138};
        s.effect_base_points = {-41, 99, 9};
        s.effect_die_sides = {1, 1, 1};
    });
    auto const with = [&](Expansion version, Op op, std::int32_t more) {
        Modifiers talents{version, 3};
        talents.add(op, false, {0x20, 0, 0}, more);
        Caster mage;
        mage.modifiers = &talents;
        std::array<int, 3> out{};
        for (std::size_t i = 0; i < 3; ++i)
            out.at(i) = amount(bolt, i, mage).at(0);
        return out;
    };
    using Amounts = std::array<int, 3>;
    BOOST_TEST((with(Expansion::classic, Op::speed, -10) == Amounts{-50, 100, 10}));
    BOOST_TEST((with(Expansion::classic, Op::melee_haste, 5) == Amounts{-40, 100, 15}));
    BOOST_TEST((with(Expansion::classic, Op::attack_power, 5) == Amounts{-40, 100, 10}));
    BOOST_TEST((with(Expansion::classic, Op::casting_speed, 5) == Amounts{-40, 100, 10}));
    BOOST_TEST((with(Expansion::classic, Op::every_effect, 1) == Amounts{-39, 101, 11}));
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST((with(version, Op::effect_1, -10) == Amounts{-50, 100, 10}));
        BOOST_TEST((with(version, Op::effect_2, 5) == Amounts{-40, 105, 10}));
        BOOST_TEST((with(version, Op::effect_3, 5) == Amounts{-40, 100, 15}));
        BOOST_TEST((with(version, Op::bonus_damage, 5) == Amounts{-40, 100, 10}));
    }
}

BOOST_AUTO_TEST_CASE(which_operations_an_amount_has)
{
    using Ops = std::array<std::optional<Op>, 3>;
    auto const with = [](std::uint16_t aura) { return made([&](auto& s) { s.effect_aura = {0, aura, 0}; }); };
    for (auto const aura : std::initializer_list<std::uint16_t>{31, 32, 33, 58, 129, 130, 171, 172})
        BOOST_TEST((amount_ops(Expansion::classic, with(aura), 1) == Ops{Op::every_effect, Op::speed, std::nullopt}), aura);
    BOOST_TEST((amount_ops(Expansion::classic, with(65), 1) == Ops{Op::every_effect, Op::casting_speed, std::nullopt}));
    BOOST_TEST((amount_ops(Expansion::classic, with(99), 1) == Ops{Op::every_effect, Op::attack_power, std::nullopt}));
    BOOST_TEST((amount_ops(Expansion::classic, with(138), 1) == Ops{Op::every_effect, Op::melee_haste, std::nullopt}));
    for (auto const aura : std::initializer_list<std::uint16_t>{0, 3, 8, 16, 36, 69, 124, 140})
        BOOST_TEST((amount_ops(Expansion::classic, with(aura), 1) == Ops{Op::every_effect, std::nullopt, std::nullopt}), aura);
    for (auto const aura : std::initializer_list<std::uint16_t>{10, 103, 183})
    {
        BOOST_TEST((amount_ops(Expansion::classic, with(aura), 1) == Ops{Op::every_effect, std::nullopt, Op::threat}));
        BOOST_TEST((amount_ops(Expansion::tbc, with(aura), 1) == Ops{Op::every_effect, Op::effect_2, Op::threat}));
        BOOST_TEST((amount_ops(Expansion::wotlk, with(aura), 1) == Ops{Op::every_effect, Op::effect_2, Op::threat}));
    }
}

// In one operation the additions come first, and the parts are added up; two operations follow each other.
BOOST_AUTO_TEST_CASE(in_what_order)
{
    auto const spell = made([](auto& s) {
        s.spell_class_set = 3;
        s.spell_class_mask = {1, 0, 0};
        s.effect_base_points = {99, 0, 0};
        s.effect_die_sides = {1, 0, 0};
    });
    Modifiers talents{Expansion::tbc, 3};
    talents.add(Op::every_effect, true, {1, 0, 0}, 20);
    talents.add(Op::every_effect, false, {1, 0, 0}, 10);
    talents.add(Op::every_effect, true, {1, 0, 0}, 30);
    talents.add(Op::effect_1, true, {1, 0, 0}, 10);
    talents.add(Op::effect_1, false, {1, 0, 0}, 5);
    Caster mage;
    mage.modifiers = &talents;
    BOOST_TEST(amount(spell, 0, mage).least == 187); // (100 + 10) and a half: 165; (165 + 5) and a tenth
}

BOOST_AUTO_TEST_CASE(charges_and_the_part_of_the_power)
{
    auto const spell = made([](auto& s) { s.spell_class_set = 4; s.spell_class_mask = {0x1000, 0, 0}; s.proc_charges = 4; });
    auto endless = spell;
    endless.proc_charges = 0;
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        Modifiers talents{version, 4};
        Caster caster;
        BOOST_TEST(charges(spell, caster) == 4U);
        BOOST_TEST(power_part(spell, caster, 0.5) == 0.5);
        caster.modifiers = &talents;
        talents.add(Op::charges, false, {0x1000, 0, 0}, 2);
        BOOST_TEST(charges(spell, caster) == 6U);
        BOOST_TEST(charges(endless, caster) == 0U);
        talents.add(Op::charges, false, {0x1000, 0, 0}, -20);
        BOOST_TEST(charges(spell, caster) == 0U);
        // The same number is the casting speed in 1.12.1.
        talents.add(Op::bonus_damage, false, {0x1000, 0, 0}, 15);
        BOOST_TEST(power_part(spell, caster, 0.5) == (version == Expansion::classic ? 0.5 : 0.65), boost::test_tools::tolerance(1e-9));
    }
}

BOOST_AUTO_TEST_SUITE_END()
