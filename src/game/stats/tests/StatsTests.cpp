// SPDX-License-Identifier: MIT
// The characteristics (Modifiers.h, Stats.h, Sources.h): eight characters of the official servers, every field their client
// was sent, from what they wear and what is on them (OfficialCharacters.h; the few we do not find are written as such);
// 100 000 changes at random then the very bits of a character made new; the three versions; what is malformed.
#include "OfficialCharacters.h"

#include "game/stats/Sources.h"
#include "game/stats/Stats.h"
#include "game/stats/tests/OfficialAvoidance.h"
#include "gamedata/BaseStats.h"
#include "gamedata/StatTables.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace cm::stats;
using cm::link::Expansion;
namespace gamedata = cm::gamedata;
using cm::stats::test::official_characters;
using cm::stats::test::OfficialCharacter;
using cm::stats::test::TestRates;

namespace
{

constexpr std::array all_versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

// The rates of a class at a level, some given, the others plain numbers.
class Rules
{
public:
    explicit Rules(Expansion version, std::vector<TestRates> given = {}) : m_version{version}, m_given{std::move(given)} {}

    [[nodiscard]] Expansion version() const noexcept { return m_version; }
    [[nodiscard]] Stats compute(Character const& c, Modifiers const& modifiers, Worn const& worn) const
    {
        return cm::stats::compute(m_version, at(c.class_id, c.level), c, modifiers, worn);
    }

private:
    [[nodiscard]] ClassLevel at(std::uint8_t class_id, std::uint8_t level) const
    {
        if (m_version == Expansion::classic)
            return StatTables::without_client(m_version).at(class_id, level);
        TestRates plain{.class_id = class_id,
                        .level = level,
                        .melee_crit_base = 0,
                        .melee_crit = 0.0005F,
                        .spell_crit_base = 0,
                        .spell_crit = 0.0002F,
                        .health_low = 0.2F,
                        .health_high = 0.1F,
                        .mana = 0.01F,
                        .ratings = {}};
        plain.ratings.fill(10.0F);
        for (auto const& rates : m_given)
            if (rates.class_id == class_id && rates.level == level)
                plain = rates;
        cm::gamedata::ClientRates rates{.melee_crit_base = static_cast<double>(plain.melee_crit_base),
                                        .melee_crit = static_cast<double>(plain.melee_crit),
                                        .spell_crit_base = static_cast<double>(plain.spell_crit_base),
                                        .spell_crit = static_cast<double>(plain.spell_crit),
                                        .health_low = static_cast<double>(plain.health_low),
                                        .health_high = static_cast<double>(plain.health_high),
                                        .mana = static_cast<double>(plain.mana),
                                        .ratings = {},
                                        .scalars = {}};
        std::ranges::copy(plain.ratings, rates.ratings.begin());
        if (m_version == Expansion::wotlk)
            rates.ratings.back() = 10;
        rates.scalars.fill(1);
        if (class_id == 2)
            rates.scalars[rating::haste_melee] = static_cast<double>(1.3F); // the client's, for a paladin
        auto out = cm::gamedata::class_level(m_version, class_id, level, rates);
        out.avoidance = cm::stats::test::official_avoidance(m_version, class_id);
        return out;
    }

    Expansion m_version;
    std::vector<TestRates> m_given;
};

// Those of the characters' own classes and levels.
Rules official_rules()
{
    std::vector<TestRates> rates;
    for (auto const& c : official_characters())
        rates.push_back(c.rates);
    return Rules{Expansion::tbc, std::move(rates)};
}

BaseStat plain_base(std::uint8_t class_id)
{
    return {{100, 100, 100, 100, 100}, 1000, class_id != 1 && class_id != 4 ? 900U : 0U};
}

Modifiers of_auras(OfficialCharacter const& c)
{
    std::vector<Contribution> lines;
    for (auto const& [source, effect] : c.auras)
        BOOST_TEST(aura_lines(Expansion::tbc, effect, source, lines), "the aura type " << effect.type);
    Modifiers modifiers;
    modifiers.add(lines);
    return modifiers;
}

Modifiers of_character(OfficialCharacter const& c)
{
    auto modifiers = of_auras(c);
    for (auto const& own : c.own)
        modifiers.add({own.channel, own.stage, 0, {Source::Kind::item, 0}, 0, own.amount});
    return modifiers;
}

// Every field, counted: those not found are returned by name.
std::vector<std::string> differences(Stats const& got, OfficialCharacter const& c)
{
    std::vector<std::string> wrong;
    auto const& sent = c.sent;
    auto const same = [&](std::string const& name, double mine, double theirs, double within = 0) {
        if (std::abs(mine - theirs) > within)
            wrong.push_back(name + " " + std::to_string(mine) + " (official " + std::to_string(theirs) + ")");
    };
    auto const real = [&](std::string const& name, float mine, float theirs, double within = 0.0011) {
        same(name, static_cast<double>(mine), static_cast<double>(theirs), within);
    };
    for (std::size_t i = 0; i < 5; ++i)
    {
        same("attribute " + std::to_string(i), got.attributes[i], sent.attributes[i]);
        same("attribute bonus " + std::to_string(i), got.attributes_up[i], sent.attributes_up[i]);
        same("attribute loss " + std::to_string(i), got.attributes_down[i], 0);
    }
    same("health", got.max_health, sent.health);
    same("mana", got.max_mana, sent.mana);
    same("rage", got.max_rage, 1000);
    same("energy", got.max_energy, 100);
    for (std::size_t i = 0; i < 7; ++i)
    {
        same("resistance " + std::to_string(i), got.resistances[i], sent.resistances[i]);
        same("resistance bonus " + std::to_string(i), got.resistances_up[i], sent.resistances_up[i]);
        same("spell damage " + std::to_string(i), got.spell_damage_up[i], sent.spell_damage[i]);
        real("spell damage percent " + std::to_string(i), got.spell_damage_factor[i], sent.spell_factor[i]);
        real("spell crit " + std::to_string(i), got.spell_crit[i].shown, sent.spell_crit);
    }
    same("power", got.attack_power.base, sent.power);
    same("power bonus", got.attack_power.up, sent.power_up);
    same("ranged power", got.ranged_attack_power.base, sent.ranged_power);
    same("ranged power bonus", got.ranged_attack_power.up, sent.ranged_power_up);
    real("ranged power percent", got.ranged_attack_power.percent, sent.ranged_power_percent);
    for (std::size_t i = 0; i < attack::count; ++i)
    {
        real("least damage " + std::to_string(i), got.attacks[i].min, sent.damage[2 * i]);
        real("most damage " + std::to_string(i), got.attacks[i].max, sent.damage[2 * i + 1]);
        same("time " + std::to_string(i), got.attacks[i].time_ms, sent.times[i]);
        real("crit " + std::to_string(i), got.attacks[i].crit.shown, sent.crits[i]);
    }
    same("block value", got.block_value, sent.block_value);
    real("block", got.block.shown, sent.block);
    real("dodge", got.dodge.shown, sent.dodge);
    real("parry", got.parry.shown, sent.parry);
    same("expertise", got.attacks[0].expertise, sent.expertise);
    same("healing", got.healing, sent.healing);
    real("mana regen", got.mana_regen, sent.mana_regen);
    real("mana regen casting", got.mana_regen_casting, sent.mana_regen_casting);
    for (std::size_t i = 0; i < sent.ratings.size(); ++i)
        same("rating " + std::to_string(i), got.ratings[i], sent.ratings[i]);
    return wrong;
}

std::string joined(std::vector<std::string> const& texts)
{
    std::string all;
    for (auto const& text : texts)
        all += (all.empty() ? "" : "; ") + text;
    return all;
}

} // namespace

BOOST_AUTO_TEST_SUITE(stats)

// What we do not find, and why; everything else is found to the last digit the client is sent.
std::map<std::pair<int, int>, std::string> const known_differences{
    // The dodge of a warrior, a druid and a hunter: the cores' constants, within 0.02 points. The expertise: a talent
    // whose effect is a script.
    {{1, 70}, "dodge 12.957209 (official 12.959840); expertise 0.000000 (official 6.000000)"},
    {{3, 57}, "dodge 11.557944 (official 11.541320)"},
    // A hand that cannot strike and a ranged weapon that is not there: sent at times, at times 0 (a warlock's off hand,
    // 0 at an entry and 1.36 at another).
    {{11, 11}, "least damage 1 0.000000 (official 3.214290); most damage 1 0.000000 (official 3.214290); "
               "least damage 2 0.000000 (official 7.364290); most damage 2 0.000000 (official 7.364290); "
               "dodge 7.322560 (official 7.326500)"},
};

BOOST_AUTO_TEST_CASE(official_characters_are_found)
{
    auto const rules = official_rules();
    for (auto const& c : official_characters())
    {
        auto const known = known_differences.find({c.class_id, c.character.level});
        std::string const expected = known == known_differences.end() ? "" : known->second;
        auto const wrong = joined(differences(rules.compute(c.character, of_character(c), c.worn), c));
        BOOST_TEST(wrong == expected, "class " << int{c.class_id} << ", level " << int{c.character.level} << ": "
                                               << wrong);
    }
}

// The health the official servers gave back every two seconds, out of combat.
BOOST_AUTO_TEST_CASE(official_health_regeneration)
{
    auto const rules = official_rules();
    std::map<int, std::pair<double, double>> const each_two_seconds{{8, {17, 17}}, {3, {21, 22}}, {2, {34, 34}}};
    for (auto const& c : official_characters())
    {
        auto const found = each_two_seconds.find(c.class_id);
        if (found == each_two_seconds.end())
            continue;
        auto const got = 2 * static_cast<double>(rules.compute(c.character, of_character(c), c.worn).health_regen);
        BOOST_TEST(got > found->second.first - 1, "class " << int{c.class_id} << ": " << got);
        BOOST_TEST(got < found->second.second + 1, "class " << int{c.class_id} << ": " << got);
    }
}

// 100 000 changes at random, sources put on and taken off in any order: after them, and all along, the character is the
// very one a new computation gives, to the bit.
BOOST_AUTO_TEST_CASE(no_drift)
{
    auto const rules = official_rules();
    auto const& c = official_characters()[1]; // the one with the most effects
    std::mt19937 random{20'261'222};
    auto const draw = [&](std::uint32_t below) { return static_cast<std::uint32_t>(random() % below); };

    // 60 sources of 1 to 4 lines, of every channel and stage, percents that have no exact binary value among them.
    std::vector<std::vector<Contribution>> sources(60);
    for (std::uint32_t i = 0; i < sources.size(); ++i)
        for (std::uint32_t n = 1 + draw(4); n > 0; --n)
        {
            Contribution line;
            line.channel = static_cast<Channel>(draw(channel_count));
            line.stage = static_cast<Stage>(draw(12)); // all but the divisor of armour
            line.effect = static_cast<std::uint8_t>(n);
            line.source = {static_cast<Source::Kind>(i % 5), 100'000 + i}; // none of the character's own
            line.spell = 1000 + draw(5);
            line.amount = static_cast<float>(static_cast<int>(draw(60)) - 20) + (draw(4) == 0 ? 0.1F : 0.0F);
            sources[i].push_back(line);
        }
    auto kept = of_character(c);
    auto const before = kept;
    auto const at_first = rules.compute(c.character, kept, c.worn);
    std::vector<bool> on(sources.size());
    auto const made_new = [&] {
        Modifiers fresh = of_character(c);
        for (std::size_t i = sources.size(); i-- > 0;) // in another order than any
            if (on[i])
                for (auto const& line : sources[i])
                    fresh.add(line);
        return fresh;
    };
    for (int change = 0; change < 100'000; ++change)
    {
        auto const i = draw(static_cast<std::uint32_t>(sources.size()));
        if (on[i])
            kept.remove(sources[i].front().source);
        else
            kept.add(sources[i]);
        on[i] = !on[i];
        if (change % 5000 == 4999)
        {
            auto const fresh = made_new();
            BOOST_TEST_REQUIRE((kept == fresh), "after " << change + 1 << " changes");
            BOOST_TEST_REQUIRE((rules.compute(c.character, kept, c.worn) == rules.compute(c.character, fresh, c.worn)));
        }
    }
    for (std::size_t i = 0; i < sources.size(); ++i)
        if (on[i])
            kept.remove(sources[i].front().source);
    BOOST_TEST((kept == before));
    BOOST_TEST((rules.compute(c.character, kept, c.worn) == at_first));
}

BOOST_AUTO_TEST_CASE(modifiers_sum)
{
    Modifiers modifiers;
    Source const a{Source::Kind::aura, 1};
    Source const b{Source::Kind::aura, 2};
    modifiers.add({Channel::armor, Stage::base, 0, {Source::Kind::item, 4}, 0, 100});
    modifiers.add({Channel::armor, Stage::base_percent, 0, {Source::Kind::passive, 7}, 7, 10});
    modifiers.add({Channel::armor, Stage::bonus, 0, a, 1, 30});
    modifiers.add({Channel::armor, Stage::bonus, 0, b, 1, -5});
    modifiers.add({Channel::armor, Stage::exclusive, 1, a, 1, 70}); // only the best counts
    modifiers.add({Channel::armor, Stage::exclusive, 1, b, 1, 40});
    modifiers.add({Channel::agility, Stage::percent, 0, a, 1, -100}); // nothing left, and nothing to divide by
    modifiers.add({Channel::agility, Stage::percent, 0, b, 1, 50});
    modifiers.add({Channel::haste, Stage::percent, 0, a, 1, -20}); // 1.2 times as long
    modifiers.add({Channel::healing, Stage::of_spirit, 0, a, 1, 25});
    // Nothing, or not a line: not kept.
    modifiers.add({Channel::armor, Stage::bonus, 0, a, 1, 0});
    modifiers.add({Channel::armor, Stage::bonus, 0, a, 1, std::numeric_limits<float>::quiet_NaN()});
    modifiers.add({Channel::armor, Stage::bonus, 0, a, 1, std::numeric_limits<float>::infinity()});
    modifiers.add({static_cast<Channel>(channel_count), Stage::bonus, 0, a, 1, 5});
    modifiers.add({Channel::armor, static_cast<Stage>(200), 0, a, 1, 5});
    BOOST_TEST(modifiers.lines().size() == 9U);
    BOOST_TEST(modifiers.parts().size() == 1U);

    auto totals = modifiers.totals();
    auto const& armor = totals[static_cast<std::size_t>(Channel::armor)];
    BOOST_TEST(armor.base == 100.0);
    BOOST_TEST(armor.base_factor == 1.1);
    BOOST_TEST(armor.up == 100.0);
    BOOST_TEST(armor.down == -5.0);
    BOOST_TEST(totals[static_cast<std::size_t>(Channel::agility)].factor == 0.0);
    BOOST_TEST(totals[static_cast<std::size_t>(Channel::haste)].factor == 100.0 / 120.0);

    BOOST_TEST(modifiers.remove(a) == 5U);
    BOOST_TEST(modifiers.remove(a) == 0U);
    BOOST_TEST(modifiers.parts().empty());
    totals = modifiers.totals();
    BOOST_TEST(totals[static_cast<std::size_t>(Channel::armor)].up == 40.0); // the second best takes its place
    BOOST_TEST(totals[static_cast<std::size_t>(Channel::agility)].factor == 1.5);
    modifiers.clear();
    BOOST_TEST((modifiers == Modifiers{}));
}

// What differs from a version to another, at level 60 with 100 of each attribute.
BOOST_AUTO_TEST_CASE(the_three_versions)
{
    for (auto const expansion : all_versions)
    {
        BOOST_TEST_CONTEXT(to_string(expansion))
        {
            Rules const rules{expansion};
            auto const of = [&](std::uint8_t class_id, Modifiers const& modifiers = {}, Worn const& worn = {}) {
                Character c;
                c.class_id = class_id;
                c.level = 60;
                c.base = plain_base(class_id);
                c.defense_skill = 300;
                c.weapon_skills = {300, 300, 300};
                c.can_parry = true;
                return rules.compute(c, modifiers, worn);
            };
            bool const classic = expansion == Expansion::classic;
            bool const wotlk = expansion == Expansion::wotlk;

            auto const warrior = of(1);
            BOOST_TEST(warrior.max_health == 1820U); // 1000 + 20 + 80 x 10
            BOOST_TEST(warrior.max_mana == 0U);
            BOOST_TEST(warrior.mana_regen == 0.0F);
            BOOST_TEST(warrior.attack_power.base == 360);
            BOOST_TEST(warrior.ranged_attack_power.base == 150);
            BOOST_TEST(warrior.resistances[0] == 200);
            BOOST_TEST(warrior.max_runic_power == (wotlk ? 1000U : 0U));
            BOOST_TEST(warrior.block_value == (wotlk ? 40U : 4U));
            BOOST_TEST(warrior.parry.value == 5.0F);
            BOOST_TEST(warrior.block.shown == 0.0F); // it does not know how
            BOOST_TEST(of(3).ranged_attack_power.base == (classic ? 310 : 210)); // agility twice in 1.12.1
            BOOST_TEST(of(7).attack_power.base == 300);                          // twice 100, or 100 + 100
            Modifiers strong;
            strong.add({Channel::strength, Stage::bonus, 0, {Source::Kind::aura, 1}, 1, 50});
            BOOST_TEST(of(7, strong).attack_power.base == (wotlk ? 350 : 400));
            auto const mage = of(8);
            BOOST_TEST(mage.max_mana == 2120U); // 900 + 20 + 80 x 15
            BOOST_TEST(mage.attack_power.base == (wotlk ? 180 : 90));

            // The ratings: nothing in 1.12.1; 10 for one percent in these tables.
            Modifiers rated;
            rated.add({Channel::rating + rating::dodge, Stage::bonus, 0, {Source::Kind::item, 1}, 0, 50});
            rated.add({Channel::rating + rating::haste_melee, Stage::bonus, 0, {Source::Kind::item, 1}, 0, 100});
            auto const paladin = of(2, rated);
            auto const plain = of(2);
            // 5 %, of which 3.3.5a leaves 1 / (1 / 88.129 + 0.956 / 5).
            BOOST_TEST(paladin.dodge.value - plain.dodge.value == (classic ? 0.0F : wotlk ? 4.93712F : 5.0F),
                       boost::test_tools::tolerance(0.0001F));
            // 2 s, 10 % faster; 13 % for a paladin of 3.3.5a (its class's scalar).
            BOOST_TEST(paladin.attacks[0].time_ms == (classic ? 2000U : wotlk ? 1770U : 1818U));

            if (classic)
            {
                // The cores' lines of level and spirit: 100 / 20 of agility, 100 / (14.77 + 39) of intellect,
                // 1.26 x 100 - 22.6 of health and (100 / 4 + 12.5) / 2 of mana a second.
                BOOST_TEST(warrior.attacks[0].crit.value == 5.0F, boost::test_tools::tolerance(0.0001F));
                BOOST_TEST(mage.spell_crit[2].value == 5.5598F, boost::test_tools::tolerance(0.0001F));
                BOOST_TEST(warrior.health_regen == 103.4F, boost::test_tools::tolerance(0.0001F));
                BOOST_TEST(mage.mana_regen == 18.75F, boost::test_tools::tolerance(0.0001F));
            }
            else
            {
                BOOST_TEST(warrior.attacks[0].crit.value == 5.0F, boost::test_tools::tolerance(0.0001F));
                BOOST_TEST(mage.mana_regen == 10.0F, boost::test_tools::tolerance(0.0001F)); // sqrt(100) x 100 x 0.01
                BOOST_TEST(warrior.health_regen == 11.25F, boost::test_tools::tolerance(0.0001F));
            }
        }
    }
}

// Under the blows of a monster the hunter's strength went under 0 (05/04/2008, 20199): -80 of strength and of stamina,
// 20 of stamina from another, one more point of defense. An odd power in the off hand, too: half of 489 is 244.
BOOST_AUTO_TEST_CASE(official_weakened_hunter)
{
    auto const rules = official_rules();
    auto const& c = official_characters().back();
    BOOST_TEST_REQUIRE(int{c.class_id} == 3);
    auto modifiers = of_character(c);
    Source const monster{Source::Kind::aura, 50};
    modifiers.add({Channel::strength, Stage::bonus, 0, monster, 1, -80});
    modifiers.add({Channel::stamina, Stage::bonus, 1, monster, 1, -80});
    modifiers.add({Channel::stamina, Stage::bonus, 0, {Source::Kind::aura, 51}, 2, 20});
    auto const got = rules.compute(c.character, modifiers, c.worn);
    BOOST_TEST(got.attributes[0] == -6);
    BOOST_TEST(got.attributes_down[0] == -80);
    BOOST_TEST(got.attributes[2] == 111);
    BOOST_TEST(got.max_health == 2371U);
    BOOST_TEST(got.attack_power.base == 381); // it stops at 0 of strength's: 381 with -26 too
    BOOST_TEST(got.attack_power.up == 108);
    BOOST_TEST(got.attacks[0].min == 127.614F, boost::test_tools::tolerance(0.0001F));
    BOOST_TEST(got.attacks[0].max == 175.084F, boost::test_tools::tolerance(0.0001F));
    BOOST_TEST(got.attacks[1].min == 75.562F, boost::test_tools::tolerance(0.0001F));
    BOOST_TEST(got.attacks[1].max == 101.822F, boost::test_tools::tolerance(0.0001F));
    modifiers.add({Channel::strength, Stage::bonus, 2, monster, 1, -20});
    BOOST_TEST(rules.compute(c.character, modifiers, c.worn).attributes[0] == -26);
    BOOST_TEST(rules.compute(c.character, modifiers, c.worn).attack_power.base == 381);
    // The intellect too: no mana from it, and a number still.
    modifiers.add({Channel::intellect, Stage::bonus, 2, monster, 1, -500});
    auto const dull = rules.compute(c.character, modifiers, c.worn);
    BOOST_TEST(dull.max_mana == c.character.base.mana);
    BOOST_TEST(dull.mana_regen == 0.0F);
}

// Rules that no character of the captures shows, read in the client's own texts and tables.
BOOST_AUTO_TEST_CASE(effects_by_five_seconds_and_penetration)
{
    for (auto const expansion : all_versions)
        BOOST_TEST_CONTEXT(to_string(expansion))
        {
            Rules const rules{expansion};
            Character priest;
            priest.class_id = 5;
            priest.level = 60;
            priest.base = plain_base(5);
            priest.base.attributes = {35, 100, 100, 100, 250};
            auto const with = [&](std::vector<AuraEffect> const& effects) {
                std::vector<Contribution> lines;
                for (auto const& effect : effects)
                    BOOST_TEST(aura_lines(expansion, effect, {Source::Kind::aura, 1}, lines));
                Modifiers modifiers;
                modifiers.add(lines);
                return rules.compute(priest, modifiers, {});
            };
            // Vitality: 8 health every 5 s, in a fight or out of it.
            auto const vital = with({{20885, 0, 161, 0, 0, 8}});
            BOOST_TEST(vital.health_regen_combat == 1.6F, boost::test_tools::tolerance(0.0001F));
            BOOST_TEST(vital.health_regen - with({}).health_regen == 1.6F, boost::test_tools::tolerance(0.0001F));
            // Spiritual Guidance, 25 % of the spirit; 1.12.1 does not say the attribute.
            std::int32_t const spirit = expansion == Expansion::classic ? 0 : 4;
            auto const guided = with({{15031, 0, 174, 126, spirit, 25}, {15031, 1, 175, spirit, 0, 25}});
            BOOST_TEST(guided.spell_damage_up[1] == 62);
            BOOST_TEST(guided.healing == 62);
            // Penetration: every spell's, one school's more, the armour's; the client is sent what is common.
            auto const piercing = with({{25975, 0, 123, 124, 0, -10}, {1, 0, 123, 4, 0, -30}, {2, 0, 123, 1, 0, -700}});
            BOOST_TEST((piercing.target_resistances == std::array<std::int32_t, 7>{-700, 0, -40, -10, -10, -10, -10}));
            BOOST_TEST(piercing.spell_penetration == -10);
        }
}

BOOST_AUTO_TEST_CASE(attacks_and_forms)
{
    Rules const rules{Expansion::tbc};
    Character c;
    c.class_id = 11;
    c.level = 60;
    c.base = plain_base(11);
    c.weapon_skills = {300, 300, 300};
    Worn worn;
    worn.weapons[0] = {100, 200, 3000, false};
    auto const standing = rules.compute(c, {}, worn);
    BOOST_TEST(standing.attack_power.base == 180); // nothing from its level
    BOOST_TEST(standing.attacks[0].min == 100.0F + 180.0F / 14 * 3, boost::test_tools::tolerance(0.0001F));
    BOOST_TEST(standing.attacks[1].max == 0.0F); // it does not hold two weapons
    BOOST_TEST(standing.attacks[2].time_ms == 0U);

    // A cat: its paws every second, whatever it holds; agility gives power; the feral power counts, no ranged one.
    Modifiers feral;
    feral.add({Channel::feral_attack_power, Stage::base, 0, {Source::Kind::item, 15}, 0, 40});
    BOOST_TEST(rules.compute(c, feral, worn).attack_power.base == 180);
    c.form = {1000, true, true};
    auto const cat = rules.compute(c, feral, worn);
    BOOST_TEST(cat.attack_power.base == 320);
    BOOST_TEST(cat.ranged_attack_power.base == 0);
    BOOST_TEST(cat.attacks[0].time_ms == 1000U);
    BOOST_TEST(cat.attacks[0].min == 60 * 0.85F + 320.0F / 14, boost::test_tools::tolerance(0.0001F));

    // Two hands: half the damage in the off one; an empty one strikes for 1. A quiver, then a slower one.
    c = {};
    c.class_id = 4;
    c.level = 60;
    c.base = plain_base(4);
    c.can_dual_wield = true;
    worn.weapons = {{{100, 200, 2000, false}, {100, 200, 2000, false}, {10, 20, 3000, false}}};
    Modifiers quiver;
    quiver.add({Channel::haste + 2, Stage::exclusive, 0, {Source::Kind::item, 19}, 1, 15});
    quiver.add({Channel::haste + 2, Stage::exclusive, 0, {Source::Kind::item, 20}, 1, 10});
    auto const rogue = rules.compute(c, quiver, worn);
    BOOST_TEST(rogue.attacks[1].max == rogue.attacks[0].max / 2, boost::test_tools::tolerance(0.0001F));
    BOOST_TEST(rogue.attacks[2].time_ms == 2609U); // 3000 / 1.15
    worn.weapons[1] = {};
    auto const power = static_cast<float>(rogue.attack_power.total);
    BOOST_TEST(rules.compute(c, {}, worn).attacks[1].max == (1 + power / 7) / 2, boost::test_tools::tolerance(0.0001F));
    worn.off_hand_taken = true;
    BOOST_TEST(rules.compute(c, {}, worn).attacks[1].max == 0.0F);
}

// Whatever the numbers, a character stays one: no trap (the sanitizers), nothing under 0 that has no sense under it.
BOOST_AUTO_TEST_CASE(numbers_without_sense)
{
    std::mt19937 random{7};
    for (auto const expansion : all_versions)
    {
        Rules const rules{expansion};
        for (int round = 0; round < 300; ++round)
        {
            Character c;
            c.class_id = static_cast<std::uint8_t>(random());
            c.level = static_cast<std::uint8_t>(random());
            for (auto& attribute : c.base.attributes)
                attribute = static_cast<std::uint16_t>(random());
            c.base.health = static_cast<std::uint32_t>(random());
            c.base.mana = static_cast<std::uint32_t>(random());
            c.defense_skill = static_cast<std::uint16_t>(random());
            c.can_block = c.can_parry = c.can_dual_wield = (random() & 1U) != 0;
            Worn worn;
            for (auto& weapon : worn.weapons)
                weapon = {1.0e6F, 1.0e6F, static_cast<std::uint32_t>(random()), false};
            Modifiers modifiers;
            for (int i = 0; i < 40; ++i)
            {
                float const huge = (random() & 1U) != 0 ? 3.0e38F : 300.0F;
                modifiers.add({static_cast<Channel>(random() % channel_count), static_cast<Stage>(random() % 13), 0,
                               {Source::Kind::aura, static_cast<std::uint32_t>(i)}, 1,
                               (random() & 1U) != 0 ? huge : -huge});
            }
            auto const got = rules.compute(c, modifiers, worn);
            BOOST_TEST_REQUIRE(got.max_health >= 1U);
            BOOST_TEST_REQUIRE(got.resistances[0] >= 0);
            BOOST_TEST_REQUIRE((got.dodge.shown >= 0 && got.dodge.shown <= 100));
        }
    }
}

BOOST_AUTO_TEST_CASE(a_weapons_rating_is_that_of_its_hand_and_a_skill_is_no_line)
{
    // "Sword skill rating": the general one without a condition, that of the hands that hold a sword with one.
    std::vector<Contribution> lines;
    BOOST_TEST(aura_lines(Expansion::tbc, {1, 0, 189, 1, 0, 12}, {}, lines));
    BOOST_TEST(aura_lines(Expansion::tbc, {2, 0, 189, 1 | 256, 0, 14, true, 2}, {}, lines));
    BOOST_TEST_REQUIRE(lines.size() == 3U);
    BOOST_TEST((lines[0].channel == Channel::rating + rating::weapon_skill));
    BOOST_TEST((lines[1].channel == Channel::rating + rating::crit_melee));
    BOOST_TEST((lines[2].channel == Channel::rating + rating::weapon_skill_off));

    // Five of health every five seconds: a passive's, not what was cast for a time.
    lines.clear();
    BOOST_TEST(aura_lines(Expansion::tbc, {3, 0, 84, 0, 0, 5}, {Source::Kind::item, 11}, lines));
    BOOST_TEST(!aura_lines(Expansion::tbc, {3, 0, 84, 0, 0, 5}, {Source::Kind::aura, 1}, lines));
    BOOST_TEST(lines.size() == 1U);

    std::vector<SkillBonus> bonuses;
    BOOST_TEST(raise_skill({4, 0, 30, 95, 0, 5}, bonuses));
    BOOST_TEST(raise_skill({5, 0, 98, 95, 0, -3}, bonuses));
    BOOST_TEST(raise_skill({6, 0, 30, 95, 0, std::numeric_limits<std::int32_t>::max()}, bonuses));
    BOOST_TEST(!raise_skill({7, 0, 30, -95, 0, 5}, bonuses));
    BOOST_TEST(!raise_skill({8, 0, 29, 1, 0, 5}, bonuses));
    BOOST_TEST((bonuses == std::vector<SkillBonus>{{95, 0x7FFF, -3}}));
}

BOOST_AUTO_TEST_CASE(auras_without_a_characteristic)
{
    std::vector<Contribution> lines;
    Source const source{Source::Kind::aura, 1};
    for (auto const expansion : all_versions)
    {
        BOOST_TEST(!aura_lines(expansion, {1, 0, 36, 17, 0, 1}, source, lines));    // a form
        BOOST_TEST(!aura_lines(expansion, {1, 0, 0xFFFF, 0, 0, 1}, source, lines)); // no aura
        BOOST_TEST(!aura_lines(expansion, {1, 0, 29, 5, 0, 1}, source, lines));     // no attribute
        BOOST_TEST(!aura_lines(expansion, {1, 0, 137, -3, 0, 1}, source, lines));
        BOOST_TEST(!aura_lines(expansion, {1, 0, 212, 5, 0, 1}, source, lines));
        if (expansion != Expansion::classic) // which has no second value
            BOOST_TEST(!aura_lines(expansion, {1, 0, 174, 126, -1, 1}, source, lines));
    }
    BOOST_TEST(lines.empty());
    // Every rating a mask names, none beyond the client's.
    BOOST_TEST(aura_lines(Expansion::tbc, {1, 0, 189, -1, 0, 10}, source, lines));
    BOOST_TEST(lines.size() == rating::count);
    // An effect that asks a weapon counts for the attacks made with one, and for no spell.
    lines.clear();
    BOOST_TEST(aura_lines(Expansion::tbc, {1, 0, 79, 127, 0, 5, true, 0xFF}, source, lines));
    BOOST_TEST(lines.size() == 3U);
    lines.clear();
    BOOST_TEST(aura_lines(Expansion::tbc, {1, 0, 52, 0, 0, 5, true, 0}, source, lines));
    BOOST_TEST(lines.empty());
}

// The rules below were read on hundreds of official characters; the numbers are those of some of them.
BOOST_AUTO_TEST_CASE(what_passes_is_no_part_of_the_character_s_own)
{
    // A dwarf hunter of level 80 (3.2.0): 177 of agility, 15 % and 2 % more by talents; 10 % of a paladin's blessing.
    Rules const rules{Expansion::wotlk};
    Character hunter;
    hunter.class_id = 3;
    hunter.level = 80;
    hunter.base = plain_base(3);
    hunter.base.attributes[1] = 177;
    Modifiers modifiers;
    modifiers.add({Channel::agility, Stage::base, 0, {Source::Kind::item, 4}, 0, 896});
    modifiers.add({Channel::agility, Stage::percent, 0, {Source::Kind::passive, 1}, 1, 15});
    auto const before = rules.compute(hunter, modifiers, {});
    BOOST_TEST(before.attributes[1] == 1233);
    BOOST_TEST(before.attributes_up[1] == 1030);
    modifiers.add({Channel::agility, Stage::percent, 0, {Source::Kind::aura, 1}, 20217, 10});
    auto const blessed = rules.compute(hunter, modifiers, {});
    BOOST_TEST(blessed.attributes[1] - blessed.attributes_up[1] == 203); // its own does not move
    BOOST_TEST(std::abs(blessed.attributes[1] - 1357) <= 1);             // the fractions are not all known
    // Weakened by three quarters: what is lost is shown as lost.
    modifiers.remove({Source::Kind::aura, 1});
    modifiers.add({Channel::agility, Stage::percent, 0, {Source::Kind::aura, 2}, 15007, -75});
    auto const weakened = rules.compute(hunter, modifiers, {});
    BOOST_TEST(weakened.attributes[1] - weakened.attributes_up[1] - weakened.attributes_down[1] == 203);
    BOOST_TEST(weakened.attributes_down[1] == -152);

    // A miner's three points of stamina are its own: a dwarf paladin of level 68 (3.3.3a), 117 by itself, 4 % and 6 %.
    Character paladin;
    paladin.class_id = 2;
    paladin.level = 68;
    paladin.base = plain_base(2);
    paladin.base.attributes[2] = 117;
    std::vector<Contribution> lines;
    BOOST_TEST(aura_lines(Expansion::wotlk, {53120, 0, 29, 2, 0, 3}, {Source::Kind::passive, 53120}, lines));
    BOOST_TEST(aura_lines(Expansion::wotlk, {31849, 1, 137, 2, 0, 4}, {Source::Kind::passive, 31849}, lines));
    BOOST_TEST(aura_lines(Expansion::wotlk, {31860, 1, 137, 2, 0, 6}, {Source::Kind::passive, 31860}, lines));
    lines.push_back({Channel::stamina, Stage::base, 0, {Source::Kind::item, 4}, 0, 324});
    Modifiers tough;
    tough.add(lines);
    auto const got = rules.compute(paladin, tough, {});
    BOOST_TEST(got.attributes[2] == 489);
    BOOST_TEST(got.attributes_up[2] == 357);
}

BOOST_AUTO_TEST_CASE(dodge_and_parry_are_worth_less_and_less)
{
    auto const close_enough = boost::test_tools::tolerance(0.0001F);
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        Rules const rules{version};
        Character warrior;
        warrior.class_id = 1;
        warrior.level = 80;
        warrior.base = plain_base(1);
        warrior.defense_skill = 400;
        warrior.can_parry = true;
        auto const with = [&](float dodge, float parry, float defense, float talent) {
            Modifiers modifiers;
            modifiers.add({Channel::rating + rating::dodge, Stage::bonus, 0, {Source::Kind::item, 1}, 0, dodge});
            modifiers.add({Channel::rating + rating::parry, Stage::bonus, 0, {Source::Kind::item, 1}, 0, parry});
            modifiers.add({Channel::rating + rating::defense, Stage::bonus, 0, {Source::Kind::item, 1}, 0, defense});
            modifiers.add({Channel::dodge, Stage::bonus, 0, {Source::Kind::passive, 1}, 1, talent});
            return rules.compute(warrior, modifiers, {});
        };
        auto const plain = with(0, 0, 0, 0);
        bool const wotlk = version == Expansion::wotlk;
        BOOST_TEST(with(0, 0, 0, 5).dodge.shown - plain.dodge.shown == 5.0F, close_enough); // a talent's, whole
        BOOST_TEST(with(200, 0, 0, 0).dodge.shown - plain.dodge.shown == (wotlk ? 16.9070F : 20.0F), close_enough); // 1 / (1 / 88.129 + 0.956 / 20)
        BOOST_TEST(with(0, 200, 0, 0).parry.shown == (wotlk ? 19.4770F : 25.0F), close_enough); // 1 / (1 / 47.0035 + 0.956 / 20)
        // 250 points of defense are 25 of skill, one percent: diminished with the rest, and nothing the fight counts again.
        auto const defended = with(200, 0, 250, 0);
        BOOST_TEST(defended.dodge.shown - plain.dodge.shown == (wotlk ? 17.5837F : 21.0F), close_enough);
        BOOST_TEST(defended.dodge.shown - defended.dodge.value == 1.0F, close_enough);
    }
}

// The client's tables, the few rows these ask.
gamedata::ItemBonuses some_bonuses(Expansion version)
{
    using gamedata::GemCondition;
    using gamedata::GemProperties;
    using gamedata::ItemEnchantment;
    gamedata::ItemBonuses book;
    book.version = version;
    using enum ItemEnchantment::Kind;
    book.enchantments = gamedata::Table<ItemEnchantment>{std::vector<ItemEnchantment>{
        {.id = 1, .kinds = {stat}, .amounts = {21}, .arguments = {32}, .condition = 63}, // a meta gem
        {.id = 2, .kinds = {stat}, .amounts = {8}, .arguments = {4}, .condition = 0},    // a red one
        {.id = 3, .kinds = {stat}, .amounts = {8}, .arguments = {7}, .condition = 0},    // a green one
        {.id = 4, .kinds = {resistance, damage, equip_spell}, .amounts = {5, 7, 0}, .arguments = {3, 0, 900}, .condition = 0},
        {.id = 5, .kinds = {stat, equip_spell}, .amounts = {0, 0}, .arguments = {3, 901}, .condition = 0}}}; // a suffix's
    book.gems = gamedata::Table<GemProperties>{std::vector<GemProperties>{
        {.id = 1, .enchantment = 1, .colors = GemProperties::meta},
        {.id = 2, .enchantment = 2, .colors = GemProperties::red},
        {.id = 3, .enchantment = 3, .colors = GemProperties::yellow | GemProperties::blue}}};
    using Is = GemCondition::Operator;
    book.gem_conditions = gamedata::Table<GemCondition>{std::vector<GemCondition>{
        {.id = 63, .left = {3, 2}, .operators = {Is::at_least, Is::at_least}, .right = {}, .numbers = {2, 1}}, // two yellow, one red
        {.id = 30, .left = {4}, .operators = {Is::more}, .right = {3}, .numbers = {}},                     // more blue than yellow
        {.id = 31, .left = {2}, .operators = {Is::less}, .right = {}, .numbers = {2}},
        {.id = 32, .left = {2}, .operators = {Is::none}, .right = {}, .numbers = {}}}};
    book.suffixes = gamedata::Table<gamedata::RandomSuffix>{std::vector<gamedata::RandomSuffix>{
        {.id = 13, .enchantments = {0, 5}, .shares = {0, 6666}}}};
    book.sets = gamedata::Table<gamedata::ItemSet>{std::vector<gamedata::ItemSet>{
        {.id = 559, .spells = {700, 701}, .pieces = {2, 3}, .required_skill = 197, .required_skill_rank = 350}}};
    book.scaling_bonuses = gamedata::Table<gamedata::ScalingBonuses>{std::vector<gamedata::ScalingBonuses>{
        {.id = 9, .kinds = {4, 7, -1, -1, -1, -1, -1, -1, -1, -1}, .shares = {5000, 7500}, .last_level = 80}}};
    book.scaling_points = gamedata::Table<gamedata::ScalingPoints>{std::vector<gamedata::ScalingPoints>{
        {.id = 70, .level = 70, .one_hand = 41, .mail_shoulder = 700, .one_hand_damage = 100, .two_hands_damage = 130, .spell_power = 250},
        {.id = 80, .level = 80, .one_hand = 56, .mail_shoulder = 878, .one_hand_damage = 120, .two_hands_damage = 156, .spell_power = 343}}};
    return book;
}

float sum_of(std::vector<Contribution> const& lines, Channel channel, Stage stage)
{
    float sum = 0;
    for (auto const& line : lines)
        if (line.channel == channel && line.stage == stage)
            sum += line.amount;
    return sum;
}

BOOST_AUTO_TEST_CASE(items_and_what_they_carry)
{
    for (auto const version : all_versions)
        BOOST_TEST_CONTEXT(to_string(version))
        {
            bool const wotlk = version == Expansion::wotlk;
            auto const book = some_bonuses(version);
            Item helm;
            helm.item_class = item_class::armor;
            helm.armor = 800;
            helm.item_set = 559;
            helm.resistances[2] = 5; // nature
            helm.bonuses[0] = {4, 30};
            helm.spells[1] = 900;
            Item ring;
            ring.item_class = item_class::armor;
            ring.armor = 100;
            ring.item_set = 559;
            std::vector<WornItem> items{{.slot = 0, .item = &helm, .enchantments = {4, 0, 1, 3, 3}},
                                        {.slot = slot::finger_1, .item = &ring, .enchantments = {0, 0, 2, 0, 0, 0, 5}, .random = -13, .suffix_points = 90}};
            auto const lines_of = [&](std::vector<GivenSpell>& spells) {
                std::vector<Contribution> lines;
                auto const gems = gem_counts(book, items);
                for (auto const& item : items)
                    item_lines(book, item, gems, lines, spells);
                return lines;
            };
            std::vector<GivenSpell> spells;
            auto const lines = lines_of(spells);
            BOOST_TEST((gem_counts(book, items) == GemCounts{1, 1, 2, 2}));
            BOOST_TEST(sum_of(lines, Channel::strength, Stage::base) == 30.0F);
            BOOST_TEST(sum_of(lines, Channel::strength, Stage::bonus) == 8.0F);
            BOOST_TEST(sum_of(lines, Channel::stamina, Stage::bonus) == 16.0F);
            BOOST_TEST(sum_of(lines, Channel::rating + rating::crit_melee, Stage::bonus) == 21.0F); // the meta gem has what it asks
            BOOST_TEST(sum_of(lines, Channel::armor + 3, Stage::bonus) == 10.0F);                   // its own and the enchantment's
            BOOST_TEST(sum_of(lines, Channel::agility, Stage::bonus) == 59.0F);                     // 90 x 0.6666
            // A ring's armour: out of the percents of the armour in 3.3.5a.
            BOOST_TEST(sum_of(lines, Channel::armor, Stage::base) == (wotlk ? 800.0F : 900.0F));
            BOOST_TEST(sum_of(lines, Channel::armor, Stage::apart) == (wotlk ? 100.0F : 0.0F));
            BOOST_TEST((spells == std::vector<GivenSpell>{{900, 0, 0}, {900, 0, 0}, {901, slot::finger_1, 59}}));
            std::array const tailor{SkillRank{197, 350}};
            BOOST_TEST((set_spells(book, items, tailor) == std::vector<SetSpell>{{559, 700}})); // two pieces, not three
            std::array const beginner{SkillRank{197, 1}};
            BOOST_TEST(set_spells(book, items, beginner).empty());

            // Without the red gem the meta gem sleeps; a broken item gives nothing, and one that is not known neither.
            items[1].broken = true;
            spells.clear();
            auto const less_lines = lines_of(spells);
            BOOST_TEST(sum_of(less_lines, Channel::rating + rating::crit_melee, Stage::bonus) == 0.0F);
            BOOST_TEST(sum_of(less_lines, Channel::agility, Stage::bonus) == 0.0F);
            items[0].item = nullptr;
            spells.clear();
            BOOST_TEST(lines_of(spells).empty());
            BOOST_TEST(spells.empty());

            BOOST_TEST(is_met(book, 0, {}));
            BOOST_TEST(!is_met(book, 99, {9, 9, 9, 9}));
            BOOST_TEST(is_met(book, 30, {0, 0, 1, 2}));
            BOOST_TEST(!is_met(book, 30, {0, 0, 2, 2}));
            BOOST_TEST(is_met(book, 31, {0, 1, 0, 0}));
            BOOST_TEST(!is_met(book, 31, {0, 2, 0, 0}));
            BOOST_TEST(!is_met(book, 32, {9, 9, 9, 9}));
        }
}

BOOST_AUTO_TEST_CASE(an_heirloom_follows_the_level)
{
    auto const book = some_bonuses(Expansion::wotlk);
    Item axe;
    axe.item_class = item_class::weapon;
    axe.delay_ms = 2000;
    axe.bonuses[0] = {3, 99};
    axe.damages[0] = {1, 2, 0};
    BOOST_TEST(at_level(book, axe, 80).bonuses[0].amount == 99); // it is none
    axe.scaling = 9;
    axe.scaling_mask = 0x4 | 0x200;
    auto const close_enough = boost::test_tools::tolerance(0.0001F);
    auto const young = at_level(book, axe, 70);
    BOOST_TEST(int{young.bonuses[0].type} == 4);
    BOOST_TEST(young.bonuses[0].amount == 20); // 41 x 0.5
    BOOST_TEST(young.bonuses[1].amount == 30); // 41 x 0.75
    BOOST_TEST(young.bonuses[2].amount == 0);
    BOOST_TEST(young.damages[0].min == 140.0F, close_enough); // 100 a second, two seconds, three tenths less
    BOOST_TEST(young.damages[0].max == 260.0F, close_enough);
    auto const old = at_level(book, axe, 200); // no more after 80
    BOOST_TEST(old.bonuses[0].amount == 28);
    axe.scaling_mask = 0x4 | 0x400 | 0x80 | 0x8000;
    auto const hammer = at_level(book, axe, 80);
    BOOST_TEST(hammer.damages[0].min == 249.6F, close_enough); // two hands: two tenths
    BOOST_TEST(hammer.armor == 878U);
    BOOST_TEST(int{hammer.bonuses[2].type} == 45);
    BOOST_TEST(hammer.bonuses[2].amount == 343);
    BOOST_TEST(at_level(book, axe, 33).bonuses[0].amount == 99); // a level the client does not say
}

BOOST_AUTO_TEST_CASE(small_rules)
{
    // Nobody resists the holy, whatever says it does.
    std::vector<Contribution> lines;
    BOOST_TEST(aura_lines(Expansion::wotlk, {1, 0, 143, 126, 0, 54}, {Source::Kind::aura, 1}, lines));
    BOOST_TEST(lines.size() == 5U);
    BOOST_TEST(sum_of(lines, Channel::armor + 1, Stage::exclusive) == 0.0F);

    // Fists are used with the skill of the bare hands; what is no kind of weapon asks none.
    Item weapon;
    weapon.item_class = item_class::weapon;
    weapon.item_subclass = 13;
    BOOST_TEST(weapon_skill(weapon) == skill_unarmed);
    weapon.item_subclass = 7;
    BOOST_TEST(weapon_skill(weapon) == 43U);
    weapon.item_subclass = 14;
    BOOST_TEST(weapon_skill(weapon) == 0U);

    // A wand strikes with the percents of its school, and not with those of the weapons.
    Rules const rules{Expansion::wotlk};
    Character priest;
    priest.class_id = 5;
    priest.level = 70;
    priest.base = plain_base(5);
    Worn worn;
    worn.weapons[2] = {.min = 100, .max = 200, .delay_ms = 1500, .wand = true, .school = 5};
    lines.clear();
    aura_lines(Expansion::wotlk, {1, 0, 79, 127, 0, 5}, {Source::Kind::aura, 1}, lines);                // all damage
    aura_lines(Expansion::wotlk, {2, 0, 79, 32, 0, 10}, {Source::Kind::passive, 2}, lines);             // the shadow's
    aura_lines(Expansion::wotlk, {3, 0, 79, 126, 0, 25, true, 4}, {Source::Kind::passive, 3}, lines);   // the wands'
    aura_lines(Expansion::wotlk, {4, 0, 79, 16, 0, 50}, {Source::Kind::passive, 4}, lines);             // the frost's
    Modifiers modifiers;
    modifiers.add(lines);
    auto const close_enough = boost::test_tools::tolerance(0.0001F);
    BOOST_TEST(rules.compute(priest, modifiers, worn).attacks[2].min == 100 * 1.05F * 1.1F * 1.25F, close_enough);

    // A tauren's twentieth is in its own health, without its fraction: a druid of level 80 (3.3.5a).
    Character tauren;
    tauren.class_id = 11;
    tauren.level = 80;
    tauren.base = {{20, 20, 20, 20, 20}, 7417, 3496};
    Modifiers endurance;
    endurance.add({Channel::health, Stage::base_percent, 0, {Source::Kind::passive, 20550}, 20550, 5});
    BOOST_TEST(rules.compute(tauren, endurance, {}).base_health == 7787U);
    BOOST_TEST(rules.compute(tauren, endurance, {}).max_health == 7807U);
    // 5 % is a hair less than that in 32 bits.
    Modifiers more;
    more.add({Channel::health, Stage::percent, 0, {Source::Kind::passive, 1}, 1, 5});
    tauren.base.health = 13'810;
    BOOST_TEST(rules.compute(tauren, more, {}).max_health == 14'521U); // 14 521.5
}

// The tables of the levels that come with the server give them their own base.
BOOST_AUTO_TEST_CASE(official_characters_have_the_base_of_our_tables)
{
    auto const folder = std::filesystem::path{CM_TABLES};
    auto const bases = cm::gamedata::BaseStats::read(folder, Expansion::tbc);
    BOOST_TEST_REQUIRE(bases.has_value(), (bases ? "" : bases.error()));
    for (auto const& c : official_characters())
        BOOST_TEST((bases->of(c.race, c.class_id, c.character.level) == c.character.base),
                   "class " << int{c.class_id} << ", level " << int{c.character.level});
}

BOOST_AUTO_TEST_SUITE_END()
