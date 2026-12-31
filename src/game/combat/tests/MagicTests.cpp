// SPDX-License-Identifier: MIT
// Spells of magic: the frequencies of official ones, missed by level and resisted by steps; what is resisted whole; the versions.
#include "game/combat/Magic.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

using namespace cm::combat;

namespace
{

// How often each share comes, by many even rolls.
std::map<int, double> shares(Expansion version, double average)
{
    std::map<int, double> out; // hundredths -> how often
    constexpr int rolls = 20000;
    for (int i = 0; i < rolls; ++i)
        out[static_cast<int>(std::lround(resisted_share(version, average, (i + 0.5) / rolls) * 100))] += 1.0 / rolls;
    return out;
}
double mean(std::map<int, double> const& of)
{
    double sum = 0;
    for (auto const& [share, often] : of)
        sum += share * often / 100;
    return sum;
}

cm::gamedata::Spell spell(std::array<std::uint8_t, 3> effects, std::array<std::uint16_t, 3> auras)
{
    cm::gamedata::Spell out;
    out.defense_type = 1;
    out.effect = effects;
    out.effect_aura = auras;
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(magic)

BOOST_AUTO_TEST_CASE(official_misses)
{
    // 3.x, a creature on a creature, then on a player; what was seen.
    constexpr std::array on_creatures{std::pair{-2, 2.26}, std::pair{-1, 2.97}, std::pair{0, 3.29}, std::pair{1, 5.22}, std::pair{2, 5.91}, std::pair{3, 16.97}};
    for (auto const& [above, seen] : on_creatures)
        BOOST_TEST(std::abs(magic_miss_chance(Expansion::wotlk, 70, 0, {.level = 70 + above}) - seen) < 0.8);
    constexpr std::array on_players{std::pair{-1, 3.87}, std::pair{0, 4.26}, std::pair{1, 5.42}, std::pair{2, 6.17}, std::pair{3, 13.87}, std::pair{4, 20.35},
        std::pair{5, 25.84}, std::pair{6, 32.96}};
    for (auto const& [above, seen] : on_players)
        BOOST_TEST(std::abs(magic_miss_chance(Expansion::wotlk, 60, 0, {.level = 60 + above, .of_a_player = true}) - seen) < 1.3);
    BOOST_TEST(magic_miss_chance(Expansion::wotlk, 80, 17, {.level = 83}) < 1e-6);
    BOOST_TEST(magic_miss_chance(Expansion::tbc, 70, 17, {.level = 73}) == 1.0); // always one in a hundred
    BOOST_TEST(magic_miss_chance(Expansion::tbc, 70, 0, {.level = 60}) == 1.0);
    BOOST_TEST(magic_miss_chance(Expansion::wotlk, 80, 0, {.level = 70}) == 0.0);
    BOOST_TEST(magic_miss_chance(Expansion::wotlk, 1, 0, {.level = 80}) == 100.0);
}

BOOST_AUTO_TEST_CASE(official_shares_resisted)
{
    // 3.x, casters of level 83 on one with 130 of resistance: 7,703 spells.
    MagicTarget target{.level = 80, .resistance = 130, .of_a_player = true};
    auto const average = average_resisted(Expansion::wotlk, 83, 0, target);
    BOOST_TEST(std::abs(average - 0.2135) < 0.003);
    auto found = shares(Expansion::wotlk, average);
    BOOST_TEST(std::abs(found[0] - 0.02) < 0.03);
    BOOST_TEST(std::abs(found[10] - 0.226) < 0.03);
    BOOST_TEST(std::abs(found[20] - 0.455) < 0.03);
    BOOST_TEST(std::abs(found[30] - 0.26) < 0.03);
    BOOST_TEST(std::abs(found[40] - 0.03) < 0.02);
    target.resistance = 75; // 10,798
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 83, 0, target) - 0.1341) < 0.003);
    // The lower levels: 0.27 of 70 at 72, 0.32 of 60 at 63, 0.13 of 35 at 75.
    target.resistance = 70;
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 72, 0, target) - 0.2686) < 0.013);
    target.resistance = 60;
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 63, 0, target) - 0.3227) < 0.016);
    target.resistance = 35;
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 75, 0, target) - 0.1263) < 0.018);
    // A creature three levels above, holy too: 55 % whole, then a tenth, two tenths.
    for (bool const holy : {false, true})
    {
        MagicTarget const boss{.level = 83, .holy = holy};
        BOOST_TEST(average_resisted(Expansion::wotlk, 80, 0, boss) == 0.06, boost::test_tools::tolerance(1e-9));
        found = shares(Expansion::wotlk, 0.06);
        BOOST_TEST(std::abs(found[0] - 0.55) < 0.001);
        BOOST_TEST(std::abs(found[10] - 0.30) < 0.001);
        BOOST_TEST(std::abs(found[20] - 0.15) < 0.001);
    }
    // 2.4.1, players on creatures of their level and creatures on players: by quarters, 94.5, 3.8, 1.3 % for an average of 1.78 %.
    found = shares(Expansion::tbc, 0.0178);
    BOOST_TEST(std::abs(found[0] - 0.945) < 0.005);
    BOOST_TEST(std::abs(found[25] - 0.038) < 0.005);
    BOOST_TEST(std::abs(found[50] - 0.013) < 0.006);
}

BOOST_AUTO_TEST_CASE(the_average_is_the_average)
{
    for (int i = 0; i <= 75; ++i)
    {
        auto const average = i / 100.0;
        BOOST_TEST(std::abs(mean(shares(Expansion::wotlk, average)) - average) < 0.001);
        // Before, the last quarter is said by whole_resisted_chance().
        auto const whole = whole_resisted_chance(Expansion::tbc, Whole::last_step, average, true) / 100;
        BOOST_TEST(std::abs(mean(shares(Expansion::tbc, average)) + (whole / 4) - average) < 0.001);
    }
    BOOST_TEST(resisted_share(Expansion::tbc, 0.75, 0.999999) == 0.75);
    BOOST_TEST(resisted_share(Expansion::wotlk, 0, 0.5) == 0.0);
    BOOST_TEST(resisted_share(Expansion::tbc, -0.1, 0.5) == -0.1);
}

BOOST_AUTO_TEST_CASE(resistance_before_3_3_5a)
{
    MagicTarget target{.level = 60, .resistance = 100, .of_a_player = true};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 0, target) == 0.25, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(average_resisted(Expansion::classic, 60, 40, target) == 0.15, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(average_resisted(Expansion::classic, 60, 400, target) == 0.0);
    BOOST_TEST(average_resisted(Expansion::classic, 10, 0, target) == 0.75); // as level 20 counts; never more than three quarters
    target.resistance = -30;
    BOOST_TEST(average_resisted(Expansion::classic, 60, 20, target) == -0.1, boost::test_tools::tolerance(1e-9));
    target = {.level = 63, .resistance = 0};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 0, target) == 0.06, boost::test_tools::tolerance(1e-9));
    target = {.level = 60, .resistance = 100, .holy = true};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 0, target) == 0.0);
}

BOOST_AUTO_TEST_CASE(what_may_be_resisted)
{
    // Whom an effect is for: 6 and 53 an enemy, 1 the caster. It changes nothing.
    auto const frostbolt = spell({6, 2, 0}, {33, 0, 0});
    auto const mind_flay = spell({3, 6, 6}, {0, 3, 33});
    auto const scripted = spell({3, 2, 0}, {0, 0, 0});          // 3.x: 251 whole of 486, by the average
    auto const for_the_caster = spell({6, 2, 0}, {12, 0, 0});   // 39 of 80
    auto const casts_another = spell({2, 77, 0}, {0, 0, 0});    // 23 of 46
    auto const fireball = spell({2, 6, 0}, {0, 3, 0});
    auto const vampiric_touch = spell({6, 6, 6}, {4, 3, 4});    // auras that do nothing by themselves: 0 of 74
    auto const swarm = spell({2, 6, 0}, {0, 226, 0});
    auto const corruption = spell({6, 0, 0}, {3, 0, 0});
    auto const mana_burn = spell({62, 0, 0}, {0, 0, 0});
    auto const polymorph = spell({6, 6, 0}, {5, 56, 0});
    auto const only_a_script = spell({3, 0, 0}, {0, 0, 0});     // 17 of 16
    auto const only_quiet = spell({6, 0, 0}, {4, 0, 0});        // 12 of 10
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        bool const old = version != Expansion::wotlk;
        BOOST_TEST_CONTEXT("version " << static_cast<int>(version))
        {
            Resistible const mixed{.whole = old ? Whole::full : Whole::half, .share = !old};
            for (auto const& one : {frostbolt, mind_flay, scripted, for_the_caster, casts_another})
                BOOST_TEST((resistible(version, one) == mixed));
            Resistible const damage{.whole = old ? Whole::last_step : Whole::never, .share = true};
            for (auto const& one : {fireball, vampiric_touch, swarm, corruption, mana_burn})
                BOOST_TEST((resistible(version, one) == damage));
            for (auto const& one : {polymorph, only_a_script, only_quiet})
                BOOST_TEST((resistible(version, one) == Resistible{.whole = Whole::full}));
            BOOST_TEST((resistible(version, {}) == Resistible{}));
            // Only the effects that reach it.
            BOOST_TEST((resistible(version, frostbolt, 0b010) == damage));
            BOOST_TEST((resistible(version, frostbolt, 0b001) == Resistible{.whole = Whole::full}));
            auto never_shared = fireball;
            never_shared.attributes_ex_e = 0x00800000;
            BOOST_TEST((resistible(version, never_shared) == Resistible{}));
        }
    }
}

BOOST_AUTO_TEST_CASE(resisted_whole)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST(whole_resisted_chance(version, Whole::full, 0.3, true) == 30.0, boost::test_tools::tolerance(1e-9));
        BOOST_TEST(whole_resisted_chance(version, Whole::full, -0.3, true) == 0.0);
        BOOST_TEST(whole_resisted_chance(version, Whole::never, 0.75, true) == 0.0);
        BOOST_TEST(whole_resisted_chance(version, Whole::half, 0.3, false) == 15.0, boost::test_tools::tolerance(1e-9));
    }
    BOOST_TEST(whole_resisted_chance(Expansion::tbc, Whole::last_step, 0.75, true) == 25.0, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(whole_resisted_chance(Expansion::tbc, Whole::last_step, 0.75, false) == 0.0); // a creature's strikes for the last quarter
    BOOST_TEST(whole_resisted_chance(Expansion::tbc, Whole::last_step, 0.2, true) == 0.0);
}

BOOST_AUTO_TEST_CASE(the_level_counts_for_the_share_alone)
{
    MagicCaster const mage{.level = 80, .hit = 17, .of_a_player = true};
    MagicTarget const boss{.level = 83};
    auto const polymorph = spell({6, 0, 0}, {5, 0, 0});
    BOOST_TEST(average_resisted(Expansion::wotlk, 80, 0, boss) == 0.06, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(average_by_resistance(Expansion::wotlk, 80, 0, boss) == 0.0);
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST(magic_chances(version, polymorph, mage, boss).resisted == 0.0);
    MagicTarget const resists{.level = 63, .resistance = 100};
    MagicCaster const at_60{.level = 60, .penetration = 40, .of_a_player = true};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 40, resists) == 0.21, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(magic_chances(Expansion::classic, polymorph, at_60, resists).resisted == 15.0, boost::test_tools::tolerance(1e-9));
}

BOOST_AUTO_TEST_CASE(the_schools_of_a_spell)
{
    std::array<std::int32_t, 7> const resistances{5000, 90, 100, 60, 0, -20, 40}; // armour, holy, fire, nature, frost, shadow, arcane
    auto const of = [&](std::uint8_t schools) {
        MagicTarget target{.level = 63};
        to_schools(target, schools, resistances);
        return target;
    };
    BOOST_TEST(of(0x04).resistance == 100);
    BOOST_TEST(of(0x0C).resistance == 60); // the one it resists least
    BOOST_TEST(of(0x14).resistance == 0);  // none is less than some
    BOOST_TEST(of(0x18).resistance == 0);
    BOOST_TEST(of(0x24).resistance == -20);
    BOOST_TEST(of(0x06).resistance == 100); // the holy counts for nothing beside another
    BOOST_TEST(!of(0x06).holy);
    BOOST_TEST(of(0x02).holy);
    BOOST_TEST(average_resisted(Expansion::tbc, 60, 0, of(0x02)) == 0.06, boost::test_tools::tolerance(1e-9));
    // The physical among them: nothing is resisted, whatever the level.
    BOOST_TEST(of(0x05).physical);
    BOOST_TEST(average_resisted(Expansion::tbc, 60, 0, of(0x05)) == 0.0);
    BOOST_TEST(average_by_resistance(Expansion::tbc, 60, 0, of(0x7F)) == 0.0);
}

BOOST_AUTO_TEST_CASE(kinds_resisted)
{
    KindResistances resistances;
    resistances.mechanic[12] = 15; // stuns
    resistances.mechanic[7] = 30;
    resistances.mechanic[11] = 10;
    resistances.dispel[1] = 5;
    auto root = spell({2, 6, 6}, {0, 26, 33});
    root.effect_mechanic = {0, 7, 11};
    BOOST_TEST(kind_resisted(root, resistances) == 30.0); // the best of its effects
    BOOST_TEST(kind_resisted(root, resistances, 0b101) == 10.0);
    root.dispel_type = 1;
    root.mechanic = 12;
    BOOST_TEST(kind_resisted(root, resistances) == 50.0);
    root.mechanic = 200;
    root.dispel_type = 200;
    BOOST_TEST(kind_resisted(root, resistances) == 30.0);
    BOOST_TEST(kind_resisted({}, resistances) == 0.0);

    // More of them resisted whole, one that does damage alone too.
    MagicTarget const target{.level = 80, .of_a_player = true, .kind_resisted = 20};
    auto bolt = spell({2, 0, 0}, {0, 0, 0});
    BOOST_TEST(magic_chances(Expansion::wotlk, bolt, {.level = 80}, target).resisted == 20.0);
    bolt.attributes_ex_c = 0x40000;
    BOOST_TEST(magic_chances(Expansion::wotlk, bolt, {.level = 80}, target).resisted == 0.0);
    BOOST_TEST(magic_chances(Expansion::wotlk, bolt, {.level = 80}, target).missed == 0.0);
}

BOOST_AUTO_TEST_CASE(how_often_in_each_version)
{
    // What was seen of players' resistances of 15 and 22 % in 3.x, spell by spell: whole 0.1 % of the damage alone, 8.0 and 10.7 % of the mixed.
    // Half is lost whole, the share of the rest is that of the damage alone.
    struct Seen
    {
        double whole = 0;
        double lost = 0;
    };
    auto const tried = [](Expansion version, cm::gamedata::Spell const& what, MagicTarget const& target) {
        MagicCaster const caster{.level = 60, .hit = 100, .of_a_player = true};
        auto const chances = magic_chances(version, what, caster, target);
        auto const may = resistible(version, what);
        auto const average = average_resisted(version, caster.level, caster.penetration, target);
        constexpr int rolls = 100000;
        std::uint64_t dice = 0x9E3779B97F4A7C15;
        auto const roll = [&] { // the same on every machine
            dice ^= dice << 13U;
            dice ^= dice >> 7U;
            dice ^= dice << 17U;
            return static_cast<double>(dice >> 11U) * 0x1.0p-53;
        };
        Seen seen;
        for (int i = 0; i < rolls; ++i)
            if (spell_hit(version, what, {}, chances, {}, {.reflected = roll(), .hit = roll()}) == SpellHit::resisted)
                seen.whole += 100.0 / rolls;
            else if (may.share)
                seen.lost += resisted_share(version, average, roll()) * 100 / rolls;
        return seen;
    };
    auto const damage = spell({2, 0, 0}, {0, 0, 0});
    auto const mixed = spell({2, 6, 0}, {0, 33, 0});
    auto const none = spell({6, 0, 0}, {5, 0, 0});
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        for (auto const resistance : {40, 100, 200})
        {
            bool const old = version != Expansion::wotlk;
            MagicTarget const target{.level = 60, .resistance = resistance, .of_a_player = true};
            auto const average = average_resisted(version, 60, 0, target) * 100;
            auto const least = old ? 1.0 : 0.0; // missed all the same, and said to be resisted
            BOOST_TEST_CONTEXT("version " << static_cast<int>(version) << ", average " << average)
            {
                auto const by_damage = tried(version, damage, target);
                BOOST_TEST(std::abs(by_damage.whole - least) < 0.5); // the last quarter begins above half
                BOOST_TEST(std::abs(by_damage.lost - average) < 0.6);
                auto const by_mixed = tried(version, mixed, target);
                BOOST_TEST(std::abs(by_mixed.whole - (old ? average + least : average / 2)) < 0.5);
                BOOST_TEST(std::abs(by_mixed.lost - (old ? 0 : average * (1 - (average / 200)))) < 0.5);
                auto const by_none = tried(version, none, target);
                BOOST_TEST(std::abs(by_none.whole - average - least) < 0.5);
                BOOST_TEST(by_none.lost == 0.0);
            }
        }
}

BOOST_AUTO_TEST_CASE(in_order)
{
    auto bolt = spell({2, 0, 0}, {0, 0, 0});
    bolt.defense_type = 1;
    MagicChances const sure{.missed = 100};
    SpellTarget all{.dead = true, .evades = true, .immune = true, .reflected = 100};
    auto const what = [&](Expansion version = Expansion::wotlk) { return spell_hit(version, bolt, all, sure, {}, {.reflected = 0.5, .hit = 0.5}); };
    BOOST_TEST((what() == SpellHit::landed));
    all.dead = false;
    BOOST_TEST((what() == SpellHit::evaded));
    all.evades = false;
    all.helped = true;
    BOOST_TEST((what() == SpellHit::immune));
    all.immune = false;
    BOOST_TEST((what() == SpellHit::landed)); // neither sent back nor missed
    all.helped = false;
    all.immune = true;
    BOOST_TEST((what() == SpellHit::reflected));
    all.reflected = 50; // the roll: half
    BOOST_TEST((what() == SpellHit::immune));
    bolt.attributes = 0x20000000;
    BOOST_TEST((what() == SpellHit::missed));
    BOOST_TEST((what(Expansion::tbc) == SpellHit::resisted));
    bolt.attributes_ex_c = 0x40;
    BOOST_TEST((what() == SpellHit::landed));
    bolt.attributes = 0;
    BOOST_TEST((what() == SpellHit::immune)); // before
}

BOOST_AUTO_TEST_CASE(one_roll_each)
{
    auto bolt = spell({2, 0, 0}, {0, 0, 0});
    bolt.defense_type = 1;
    MagicChances const magic{.missed = 10, .resisted = 20, .deflected = 5};
    Table weapon;
    weapon.chances = {10, 15, 5, 0, 8}; // missed, dodged, parried, glancing, blocked
    SpellTarget const target{.kind_resisted = 20, .deflected = 5};
    auto const at = [&](double percent, Expansion version = Expansion::wotlk) { return spell_hit(version, bolt, target, magic, weapon, {.hit = percent / 100}); };
    BOOST_TEST((at(9) == SpellHit::missed));
    BOOST_TEST((at(29) == SpellHit::resisted));
    BOOST_TEST((at(34) == SpellHit::deflected));
    BOOST_TEST((at(36) == SpellHit::landed));
    for (auto const by : {std::uint8_t{2}, std::uint8_t{3}})
    {
        bolt.defense_type = by;
        BOOST_TEST((at(9) == SpellHit::missed));
        BOOST_TEST((at(9, Expansion::classic) == SpellHit::missed)); // an ability says it, in every version
        BOOST_TEST((at(29) == SpellHit::resisted));
        BOOST_TEST((at(44) == SpellHit::dodged));
        BOOST_TEST((at(49) == SpellHit::parried));
        BOOST_TEST((at(54) == SpellHit::deflected));
        BOOST_TEST((at(54, Expansion::tbc) == SpellHit::blocked)); // nothing deflects yet
        BOOST_TEST((at(62) == SpellHit::blocked));
        BOOST_TEST((at(64) == SpellHit::landed));
        bolt.attributes_ex_c = 0x40000;
        BOOST_TEST((at(14) == SpellHit::dodged)); // neither missed nor resisted
        bolt.attributes_ex_c = 0;
    }
    bolt.defense_type = 0;
    BOOST_TEST((at(0) == SpellHit::landed));
}

BOOST_AUTO_TEST_CASE(what_the_client_is_told)
{
    MagicChances const chances{.missed = 10, .resisted = 20};
    BOOST_TEST((magic_outcome(Expansion::wotlk, chances, 0.05) == MagicOutcome::missed));
    BOOST_TEST((magic_outcome(Expansion::tbc, chances, 0.05) == MagicOutcome::resisted));
    BOOST_TEST((magic_outcome(Expansion::classic, chances, 0.05) == MagicOutcome::resisted));
    BOOST_TEST((magic_outcome(Expansion::wotlk, chances, 0.2) == MagicOutcome::resisted));
    BOOST_TEST((magic_outcome(Expansion::wotlk, chances, 0.31) == MagicOutcome::landed));
    BOOST_TEST(magic_critical_chance(true, 20, -5) == 15.0);
    BOOST_TEST(magic_critical_chance(true, 20, 500) == 100.0);
    BOOST_TEST(magic_critical_chance(false, 20, 0) == 0.0);
}

BOOST_AUTO_TEST_SUITE_END()
